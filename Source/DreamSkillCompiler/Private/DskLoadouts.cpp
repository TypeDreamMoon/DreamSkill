// Copyright DreamMoon. All Rights Reserved.

#include "DskLoadouts.h"
#include "DskAssembly.h"
#include "DskExpand.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"

namespace UE::DreamSkill::Compiler::Loadouts
{
	using FObject = TSharedPtr<FJsonObject>;
	using FSlots = TMap<FString, FString>;

	// The manifest is an authoring recipe. Runtime consumers only need the resulting ordinary .dsks.
	struct FKit
	{
		FString Id, Base;
		FSlots Slots;
	};

	struct FBase
	{
		FSlots Skills;
		bool bHasCharacter = false;
		bool bHasTree = false;
	};

	static bool Symbol(const FString& Name)
	{
		if (Name.IsEmpty() || Name.Len() >= NAME_SIZE || Name.Equals(TEXT("None"), ESearchCase::IgnoreCase)) { return false; }
		const FString Upper = Name.ToUpper();
		if (Upper == TEXT("CON") || Upper == TEXT("NUL") || Upper == TEXT("PRN") || Upper == TEXT("AUX") ||
			(Upper.Len() == 4 && (Upper.StartsWith(TEXT("COM")) || Upper.StartsWith(TEXT("LPT"))) && FChar::IsDigit(Upper[3]))) { return false; }
		TArray<Lang::FToken> Tokens;
		TArray<Lang::FDiagnostic> Errors;
		return Lang::Tokenize(Name, Tokens, Errors) && Tokens.Num() == 2 && Tokens[0].Is(Lang::ETokenKind::Identifier);
	}

	static FString Digest(const FString& Source)
	{
		const FTCHARToUTF8 Bytes(*Source, Source.Len());
		FSHAHash Hash;
		FSHA1::HashBuffer(Bytes.Get(), Bytes.Length(), Hash.Hash);
		return Hash.ToString();
	}

	static FString Stamp(const FString& File, const FString& Id, const FString& Body)
	{
		const FString Owner = TEXT("// DreamSkill.Loadout/1 ") + FPaths::GetCleanFilename(File);
		return Owner + TEXT(" ") + Digest(Owner + TEXT("\n") + Id + TEXT("\n") + Body) + TEXT("\n") + Body;
	}

	struct FPlanner
	{
		TFunctionRef<bool(const FString&, FString&)> Read;
		FLoadoutPlan& Plan;
		TArray<FIssue>& Issues;
		FString Folder;
		TMap<FString, FKit> Characters, Weapons;
		TMap<FString, FBase> Bases;
		TSet<FString> Reserved, CheckedSkills;
		int64 GeneratedChars = 0;
		TMap<FString, FString> Snapshot;

		FPlanner(TFunctionRef<bool(const FString&, FString&)> InRead, FLoadoutPlan& InPlan, TArray<FIssue>& InIssues)
			: Read(InRead), Plan(InPlan), Issues(InIssues), Folder(FPaths::GetPath(Plan.Manifest)) {}

		bool Error(const TCHAR* Code, FString Reason, Lang::FSpan Span = {})
		{
			Issues.Add(FIssue{Plan.Manifest, {Code, MoveTemp(Reason), Span}});
			return false;
		}

		bool Fetch(const FString& Path, FString& Text)
		{
			if (const auto* Existing = Snapshot.Find(Path)) { Text = *Existing; return true; }
			if (!Read(Path, Text)) { return false; }
			Snapshot.Add(Path, Text);
			return true;
		}

		bool Parse(FObject& Root)
		{
			FString Text;
			if (!Fetch(Plan.Manifest, Text) || Text.IsEmpty() || Text.Len() > 1024 * 1024)
			{
				return Error(TEXT("DSK8100"), TEXT("Cannot read loadout manifest or its size exceeds 1 Mi characters."));
			}
			if (Text[0] == 0xfeff) { Text.RightChopInline(1); }
			// FJsonObject would silently merge duplicate keys before schema validation.
			auto Reader = TJsonReaderFactory<>::Create(Text);
			TArray<TSet<FString>> Fields;
			EJsonNotation Token;
			while (Reader->ReadNext(Token))
			{
				if (Token == EJsonNotation::ObjectEnd || Token == EJsonNotation::ArrayEnd)
				{
					if (Fields.IsEmpty()) { return Error(TEXT("DSK8101"), TEXT("Unexpected container end.")); }
					Fields.Pop();
					continue;
				}
				const auto& Key = Reader->GetIdentifier();
				if (!Fields.IsEmpty() && !Key.IsEmpty())
				{
					bool bExisted = false;
					Fields.Last().Add(Key, &bExisted);
					if (bExisted)
					{
						return Error(TEXT("DSK8101"), TEXT("Duplicate or case-colliding manifest key: ") + Key,
							{0, 0, int32(Reader->GetLineNumber()), int32(Reader->GetCharacterNumber())});
					}
				}
				if (Token == EJsonNotation::ArrayStart || Token == EJsonNotation::ObjectStart)
				{
					if (Fields.Num() >= 8) { return Error(TEXT("DSK8101"), TEXT("Loadout manifest nesting is too deep.")); }
					Fields.AddDefaulted();
				}
			}
			if (!Reader->GetErrorMessage().IsEmpty() || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root)
			{
				return Error(TEXT("DSK8101"), TEXT("Expected a JSON object. ") + Reader->GetErrorMessage(),
					{0, 0, int32(Reader->GetLineNumber()), int32(Reader->GetCharacterNumber())});
			}
			return true;
		}

		bool Schema(const FString& Name, const FObject& Object, std::initializer_list<const TCHAR*> Allowed)
		{
			for (const auto& Field : Object->Values)
			{
				bool bKnown = false;
				const FString Label(*Field.Key);
				for (const TCHAR* Key : Allowed) { if (Label.Equals(Key)) { bKnown = true; break; } }
				if (!bKnown) { return Error(TEXT("DSK8102"), Name + TEXT(": unknown field ") + Label); }
			}
			return true;
		}

		bool ReadSlots(const FString& Name, const FObject& Parent, const TCHAR* Key, FSlots& Out, bool bRequired)
		{
			if (!bRequired && !Parent->HasField(Key)) { return true; }
			const FObject* Object = nullptr;
			if (!Parent->TryGetObjectField(Key, Object) || (bRequired && (*Object)->Values.IsEmpty()))
			{
				return Error(TEXT("DSK8102"), Name + TEXT(".") + Key + TEXT(": expected a slot map."));
			}
			for (const auto& Field : (*Object)->Values)
			{
				const FString Slot(*Field.Key);
				if (!Symbol(Slot) || Field.Value->Type != EJson::String || !Symbol(Field.Value->AsString()))
				{
					return Error(TEXT("DSK8103"), Name + TEXT(".") + Key + TEXT(".") + Slot + TEXT(": expected slot and skill IDs."));
				}
				Out.Add(Slot, Field.Value->AsString());
			}
			return true;
		}

		bool Kits(const FObject& Group, bool bCharacter)
		{
			for (const auto& Field : Group->Values)
			{
				const FString Id(*Field.Key);
				const FString Name = (bCharacter ? TEXT("Characters.") : TEXT("Weapons.")) + Id;
				if (!Symbol(Id) || Field.Value->Type != EJson::Object)
				{
					return Error(TEXT("DSK8103"), Name + TEXT(": expected an identifier and an object."));
				}
				const FObject& Object = Field.Value->AsObject();
				FKit& Kit = (bCharacter ? Characters : Weapons).Add(Id);
				Kit.Id = Id;
				if (bCharacter)
				{
					if (!Schema(Name, Object, {TEXT("Base"), TEXT("Skills")})) { return false; }
					if (!Object->HasTypedField<EJson::String>(TEXT("Base")) || !Symbol(Kit.Base = Object->GetStringField(TEXT("Base"))))
					{
						return Error(TEXT("DSK8103"), Name + TEXT(".Base: expected the stem of a sibling .dsks."));
					}
				}
				else if (!Schema(Name, Object, {TEXT("Skills")})) { return false; }
				if (!ReadSlots(Name, Object, TEXT("Skills"), Kit.Slots, !bCharacter)) { return false; }
			}
			return true;
		}

		bool LoadRecipe(const FString& Id, const FObject& Object, FLoadoutOutput& Output, FSlots& Overrides)
		{
			const FString Name = TEXT("Loadouts.") + Id;
			if (!Schema(Name, Object, {TEXT("Character"), TEXT("Weapons"), TEXT("Overrides"), TEXT("Tree")})) { return false; }
			if (!Object->HasTypedField<EJson::String>(TEXT("Character")) || !Object->HasTypedField<EJson::Array>(TEXT("Weapons")))
			{
				return Error(TEXT("DSK8102"), Name + TEXT(": expected Character ID and Weapons array."));
			}
			Output.Id = Id;
			Output.Path = Folder / (Id + TEXT(".dsks"));
			Output.Character = Object->GetStringField(TEXT("Character"));
			const auto* Kit = Characters.Find(Output.Character);
			if (!Kit || !Kit->Id.Equals(Output.Character))
			{
				return Error(TEXT("DSK8104"), Name + TEXT(": unknown character ") + Output.Character);
			}
			Output.Base = Kit->Base;
			for (const auto& Element : Object->GetArrayField(TEXT("Weapons")))
			{
				if (Element->Type != EJson::String) { return Error(TEXT("DSK8103"), Name + TEXT(": expected weapon ID.")); }
				const FString Weapon = Element->AsString();
				const auto* Found = Weapons.Find(Weapon);
				if (!Found || !Found->Id.Equals(Weapon) || Output.Weapons.Contains(Weapon))
				{
					return Error(TEXT("DSK8104"), Name + TEXT(": unknown or repeated weapon ") + Weapon);
				}
				Output.Weapons.Add(Weapon);
			}
			if (Object->HasField(TEXT("Tree")))
			{
				if (!Object->HasTypedField<EJson::String>(TEXT("Tree")) ||
					!(Output.Tree = Object->GetStringField(TEXT("Tree"))).EndsWith(TEXT(".dtr"), ESearchCase::CaseSensitive) ||
					!Symbol(Output.Tree.LeftChop(4)))
				{
					return Error(TEXT("DSK8103"), Name + TEXT(".Tree: expected a sibling Name.dtr file."));
				}
			}
			return ReadSlots(Name, Object, TEXT("Overrides"), Overrides, false);
		}

		bool Base(const FKit& Kit)
		{
			const FString Path = Folder / (Kit.Base + TEXT(".dsks"));
			auto Lookup = [this](const FString& File, FString& Text) { return Fetch(File, Text); };
			FCompiledSet BaseSet;
			TArray<FIssue> Local;
			if (!CompileDraft(Path, Lookup, BaseSet, Local))
			{
				Error(TEXT("DSK8105"), TEXT("Characters.") + Kit.Id + TEXT(": cannot compile base ") + Kit.Base);
				Issues.Append(MoveTemp(Local));
				return false;
			}
			// Preserve authored spelling even when FName case preservation is disabled.
			Assembly::FInput Input(Lookup);
			Input.Root = Folder;
			Lang::FDocument Expanded;
			FString BasePath;
			if (!Input.Read(FPaths::GetCleanFilename(Path), TEXT("dsks"), BasePath, Issues) ||
				!Input.Load(BasePath, Issues) || !Expand(Input.Sources, BasePath, Expanded, Issues)) { return false; }
			if (!Expanded.Nodes[Expanded.Root].Name.Equals(Kit.Base))
			{
				return Error(TEXT("DSK8105"), TEXT("Base ID spelling must match ") + Kit.Base);
			}
			for (const auto& File : Input.Sources)
			{
				const auto& Decl = File.Value.Nodes[File.Value.Root];
				if (Decl.Kind == Lang::ENodeKind::SkillSet && Reserved.Contains(Decl.Name))
				{
					return Error(TEXT("DSK8106"), TEXT("Cannot generate over ancestor set: ") + Decl.Name);
				}
			}
			FBase& Info = Bases.Add(Kit.Id);
			for (int32 Index : Expanded.Nodes[Expanded.Root].Children)
			{
				const auto& Node = Expanded.Nodes[Index];
				if (Node.Name.Equals(TEXT("Character")))
				{
					Info.bHasCharacter = true;
					if (!Expanded.Slice(Node.ValueSpan).Equals(Kit.Id))
					{
						return Error(TEXT("DSK8105"), Kit.Base + TEXT(".dsks: Character must match ") + Kit.Id);
					}
				}
				else if (Node.Name.Equals(TEXT("Tree"))) { Info.bHasTree = true; }
				else if (Node.Name.Equals(TEXT("Skills")))
				{
					for (int32 Child : Node.Children)
					{
						const auto& Field = Expanded.Nodes[Child];
						Info.Skills.Add(Field.Name, Expanded.Slice(Field.ValueSpan));
					}
				}
			}
			return true;
		}

		// A weapon may be unselected or completely overridden. Check its source anyway
		// without inventing a frame rate, input map, or action routes for an unused kit.
		bool CheckSkills(const FString& Name, const FSlots& Slots)
		{
			for (const auto& Field : Slots)
			{
				const auto& Id = Field.Value;
				if (const auto* Previous = CheckedSkills.Find(Id); Previous && Previous->Equals(Id)) { continue; }
				auto Lookup = [this](const FString& File, FString& Text) { return Fetch(File, Text); };
				Assembly::FInput Input(Lookup);
				Input.Root = Folder;
				FString File;
				Lang::FDocument Expanded;
				if (!Input.Read(Id + TEXT(".dsk"), TEXT("dsk"), File, Issues) ||
					!Input.Load(File, Issues) || !Expand(Input.Sources, File, Expanded, Issues) ||
					!Expanded.Nodes[Expanded.Root].Name.Equals(Id))
				{
					return Error(TEXT("DSK8104"), Name + TEXT(".") + Field.Key + TEXT(": cannot resolve skill ") + Id);
				}
				CheckedSkills.Add(Id);
			}
			return true;
		}

		bool Merge(FLoadoutOutput& Output, const FKit& Kit, bool bCharacter)
		{
			const FString Origin = (bCharacter ? TEXT("Character.") : TEXT("Weapon.")) + Kit.Id;
			for (const auto& Field : Kit.Slots)
			{
				if (auto Existing = Output.Skills.CreateConstKeyIterator(Field.Key))
				{
					if (bCharacter && Existing.Value().Equals(Field.Value) && Existing.Key().Equals(Field.Key)) { continue; }
					return Error(TEXT("DSK8106"), Output.Id + TEXT(": slot ") + Field.Key + TEXT(" from ") + Origin +
						TEXT(" conflicts with ") + Output.SlotOrigins.FindRef(Field.Key));
				}
				Output.Skills.Add(Field.Key, Field.Value);
				Output.SlotOrigins.Add(Field.Key, Origin);
			}
			return true;
		}

		bool Compile(FLoadoutOutput& Output, const FSlots& Overrides)
		{
			const auto& Kit = Characters.FindChecked(Output.Character);
			const auto& Info = Bases.FindChecked(Output.Character);
			Output.Skills = Info.Skills;
			for (const auto& Field : Output.Skills) { Output.SlotOrigins.Add(Field.Key, TEXT("Base.") + Kit.Base); }
			if (!Merge(Output, Kit, true)) { return false; }
			for (const auto& Weapon : Output.Weapons)
			{
				if (!Merge(Output, Weapons.FindChecked(Weapon), false)) { return false; }
			}
			for (const auto& Field : Overrides)
			{
				auto It = Output.Skills.CreateKeyIterator(Field.Key);
				if (!It || !It.Key().Equals(Field.Key)) { return Error(TEXT("DSK8107"), Output.Id + TEXT(": no slot to override: ") + Field.Key); }
				It.Value() = Field.Value;
				Output.SlotOrigins.Add(Field.Key, TEXT("Override.") + Output.Id);
			}

			Output.Skills.KeySort([](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
			FString Body = TEXT("SkillSet ") + Output.Id + TEXT(" : ") + Output.Base + TEXT("\n{\n");
			if (!Info.bHasCharacter) { Body += TEXT("    Character = ") + Output.Character + TEXT("\n"); }
			if (!Output.Tree.IsEmpty())
			{
				Body += (Info.bHasTree ? TEXT("    Override Tree = \"") : TEXT("    Tree = \"")) + Output.Tree + TEXT("\"\n");
			}
			Body += TEXT("    Override Skills {\n");
			for (const auto& Field : Output.Skills) { Body += TEXT("        ") + Field.Key + TEXT(" = ") + Field.Value + TEXT("\n"); }
			Body += TEXT("    }\n}\n");
			Output.Source = Stamp(Plan.Manifest, Output.Id, Body);
			GeneratedChars += Output.Source.Len();
			if (GeneratedChars > 32 * 1024 * 1024)
			{
				return Error(TEXT("DSK8102"), TEXT("Generated output exceeds 32 Mi characters. Split this manifest."));
			}
			FString Existing;
			if (!Fetch(Output.Path, Existing)) { Output.Status = ELoadoutStatus::New; }
			else
			{
				const bool bCRLF = Existing.Contains(TEXT("\r\n"));
				Existing.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
				int32 Break;
				if (!Existing.FindChar(TEXT('\n'), Break) ||
					!Existing.Equals(Stamp(Plan.Manifest, Output.Id, Existing.Mid(Break + 1))))
				{
					return Error(TEXT("DSK8108"), Output.Id + TEXT(".dsks: unmanaged, manually edited or owned by another manifest."));
				}
				Output.Status = Existing.Equals(Output.Source) ? ELoadoutStatus::Current : ELoadoutStatus::Update;
				if (bCRLF) { Output.Source.ReplaceInline(TEXT("\n"), TEXT("\r\n")); }
			}
			FCompiledSet Candidate;
			TArray<FIssue> Local;
			if (!CompileDraft(Output.Path, [&](const FString& File, FString& Text)
			{
				if (File.Equals(Output.Path)) { Text = Output.Source; return true; }
				return Fetch(File, Text);
			}, Candidate, Local))
			{
				Output.Status = ELoadoutStatus::Conflict;
				Error(TEXT("DSK8109"), Output.Id + TEXT(": generated set cannot compile."));
				Issues.Append(MoveTemp(Local));
				return false;
			}
			Output.Fingerprint = MoveTemp(Candidate.Fingerprint);
			return true;
		}

		bool Run()
		{
			const FString File = FPaths::GetCleanFilename(Plan.Manifest);
			const FString Ext = TEXT(".loadouts.json");
			if (!File.EndsWith(Ext, ESearchCase::CaseSensitive) || File.Len() <= Ext.Len() ||
				File.Contains(TEXT("\n")) || File.Contains(TEXT("\r")))
			{
				return Error(TEXT("DSK8100"), TEXT("Expected Name.loadouts.json."));
			}
			FObject Root;
			if (!Parse(Root) || !Schema(TEXT("Manifest"), Root, {TEXT("Version"), TEXT("Characters"), TEXT("Weapons"), TEXT("Loadouts")})) { return false; }
			if (!Root->HasTypedField<EJson::Number>(TEXT("Version")) || Root->GetNumberField(TEXT("Version")) != 1 ||
				!Root->HasTypedField<EJson::Object>(TEXT("Characters")) || !Root->HasTypedField<EJson::Object>(TEXT("Weapons")) ||
				!Root->HasTypedField<EJson::Object>(TEXT("Loadouts")))
			{
				return Error(TEXT("DSK8102"), TEXT("Expected Version 1 and Characters, Weapons, Loadouts objects."));
			}
			if (!Kits(Root->GetObjectField(TEXT("Characters")), true) || !Kits(Root->GetObjectField(TEXT("Weapons")), false)) { return false; }
			TMap<FString, TSharedPtr<FJsonValue>> Recipes;
			for (const auto& Field : Root->GetObjectField(TEXT("Loadouts"))->Values)
			{
				Recipes.Add(FString(*Field.Key), Field.Value);
				Reserved.Add(FString(*Field.Key));
			}
			if (Characters.IsEmpty() || Recipes.IsEmpty()) { return Error(TEXT("DSK8102"), TEXT("Declare at least one character and one loadout.")); }
			for (const auto& Field : Characters)
			{
				if (Recipes.Contains(Field.Value.Base)) { return Error(TEXT("DSK8106"), TEXT("Cannot generate over base: ") + Field.Value.Base); }
				if (!Base(Field.Value) || !CheckSkills(TEXT("Characters.") + Field.Key, Field.Value.Slots)) { return false; }
			}
			for (const auto& Field : Weapons)
			{
				if (!CheckSkills(TEXT("Weapons.") + Field.Key, Field.Value.Slots)) { return false; }
			}
			TArray<FString> Ids;
			Recipes.GetKeys(Ids);
			Ids.Sort();
			for (const FString& Id : Ids)
			{
				const auto& Recipe = Recipes.FindChecked(Id);
				if (!Symbol(Id) || Recipe->Type != EJson::Object) { return Error(TEXT("DSK8103"), TEXT("Invalid loadout: ") + Id); }
				auto& Output = Plan.Outputs.AddDefaulted_GetRef();
				FSlots Overrides;
				if (LoadRecipe(Id, Recipe->AsObject(), Output, Overrides) && CheckSkills(TEXT("Loadouts.") + Id, Overrides))
				{
					Compile(Output, Overrides);
					if (GeneratedChars > 32 * 1024 * 1024) { return false; }
				}
			}
			if (!Issues.IsEmpty()) { return false; }
			TArray<FString> Files;
			Snapshot.GetKeys(Files);
			Files.Sort();
			FString Revision;
			for (const FString& Path : Files)
			{
				Revision += Digest(Path) + Digest(Snapshot.FindChecked(Path));
			}
			Plan.Revision = Digest(Revision);
			return true;
		}
	};
}

namespace UE::DreamSkill::Compiler
{
	bool ParseLoadoutManifest(const FString& Source, TSharedPtr<FJsonObject>& Root, FString& Error)
	{
		FLoadoutPlan Plan;
		TArray<FIssue> Issues;
		Error.Reset();
		Root.Reset();
		auto Read = [&Source](const FString&, FString& Text) { Text = Source; return true; };
		if (Loadouts::FPlanner(Read, Plan, Issues).Parse(Root)) { return true; }
		Error = Issues[0].Diagnostic.Message;
		return false;
	}

	bool PlanLoadoutsDraft(const FString& Manifest, TFunctionRef<bool(const FString&, FString&)> Read,
		FLoadoutPlan& Out, TArray<FIssue>& Issues)
	{
		const FString Path = FPaths::ConvertRelativePathToFull(Manifest);
		Out = FLoadoutPlan{};
		Out.Manifest = Path;
		Issues.Reset();
		return Loadouts::FPlanner(Read, Out, Issues).Run();
	}

	bool PlanLoadouts(const FString& Manifest, FLoadoutPlan& Out, TArray<FIssue>& Issues)
	{
		return PlanLoadoutsDraft(Manifest, [](const FString& Path, FString& Text)
		{
			return FFileHelper::LoadFileToString(Text, *Path);
		}, Out, Issues);
	}
}
