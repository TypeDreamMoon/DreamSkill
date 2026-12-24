// Copyright DreamMoon. All Rights Reserved.

#include "DskReferenceIndex.h"
#include "DskRouteCases.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"

namespace UE::DreamSkill::Compiler::RefIndex
{
	struct FSidecarField
	{
		TArray<FString> Owners;
		FString Key, Value;
		FReferenceSite Name, Content;
		EJsonNotation Type;
	};

	// TJsonReader owns JSON grammar, unescaping and nesting. Pair its names/values with
	// their raw string spans, counting escaped quotes and CRLF without searching by value.
	static bool Properties(const FString& File, const FString& Body, TArray<FSidecarField>& Out)
	{
		const int32 Bom = Body.Len() && Body[0] == TCHAR(0xfeff) ? 1 : 0;
		int32 Cursor = Bom, Line = 1, Start = Bom;
		auto NextString = [&]()
		{
			while (Cursor < Body.Len() && Body[Cursor] != '"')
			{
				const TCHAR Ch = Body[Cursor++];
				if (Ch == '\r' || Ch == '\n')
				{
					if (Ch == '\r' && Cursor < Body.Len() && Body[Cursor] == '\n') { ++Cursor; }
					Start = Cursor;
					++Line;
				}
			}
			const int32 First = ++Cursor;
			while (Cursor < Body.Len() && Body[Cursor] != '"') { Cursor += Body[Cursor] == '\\' ? 2 : 1; }
			const int32 End = Cursor++;
			return FReferenceSite{File, Line, First - Start + 1, FMath::Max(1, End - First)};
		};
		TArray<FString> Owners;
		const auto Reader = TJsonReaderFactory<>::Create(Body.Mid(Bom));
		EJsonNotation Type;
		while (Reader->ReadNext(Type))
		{
			if (Type == EJsonNotation::Error || Owners.Num() > 32) { return false; }
			if (Type == EJsonNotation::ObjectEnd || Type == EJsonNotation::ArrayEnd)
			{
				if (Owners.IsEmpty()) { return false; }
				Owners.Pop();
				continue;
			}
			const FString& Id = Reader->GetIdentifier();
			if (Owners.Num() && !Owners.Last().EndsWith(TEXT("Array")) && Id.IsEmpty()) { return false; }
			auto& Property = Out.AddDefaulted_GetRef();
			Property.Type = Type;
			Property.Key = Id;
			Property.Owners = Owners;
			if (!Id.IsEmpty()) { Property.Name = NextString(); }
			if (Type == EJsonNotation::String)
			{
				Property.Value = FString(Reader->GetValueAsString());
				Property.Content = NextString();
			}
			if (Type == EJsonNotation::ObjectStart || Type == EJsonNotation::ArrayStart)
			{
				Owners.Add(Type == EJsonNotation::ArrayStart ? Id + TEXT("Array") : Id);
			}
		}
		return Reader->GetErrorMessage().IsEmpty() && Owners.IsEmpty();
	}

	// Parse against the same strict schema as batch verification. No transient publication or
	// simulation is necessary to navigate authored expectations in an unsaved text snapshot.
	void ReadCaseSites(const FString& File, const FString& Text,
		TFunctionRef<void(const TCHAR*, const FString&, const FReferenceSite&, const FString&)> Visit)
	{
		TArray<FString> Sets;
		TArray<FIssue> Issues;
		TArray<FSidecarField> Fields;
		if (!ReadRouteCaseSets(File, Text, Sets, Issues) || !Properties(File, Text, Fields)) { return; }
		FString Previous, Next;
		for (const auto& Field : Fields)
		{
			const auto& Path = Field.Owners;
			if (Path.Num() == 2 && Path[1] == TEXT("SetsArray"))
			{
				Visit(TEXT("CaseSet"), Field.Value, Field.Content, {});
				continue;
			}
			if (Path.Num() < 2 || Path[1] != TEXT("CasesArray")) { continue; }
			if (Path.Num() == 2 && Field.Type == EJsonNotation::ObjectStart)
			{
				Next = TEXT("Idle");
				continue;
			}
			if (Path.Num() < 4 || Path[3] != TEXT("StepsArray")) { continue; }
			if (Path.Num() == 4 && Field.Type == EJsonNotation::ObjectStart)
			{
				// An edge originates at the previous step's post-state, independent of JSON field order.
				Previous = Next;
				continue;
			}
			if (Field.Type != EJsonNotation::String) { continue; }
			if (Path.Num() == 5 && Field.Key == TEXT("State"))
			{
				Next = Field.Value;
				if (Next.Contains(TEXT("."))) { Visit(TEXT("CaseState"), Next, Field.Content, Previous); }
			}
			else if (Path.Num() == 5 && Field.Key == TEXT("Edge") && Field.Value != TEXT("None"))
			{
				Visit(TEXT("CaseEdge"), Field.Value, Field.Content, Previous);
			}
			else if (Path.Num() == 6 && Path[5] == TEXT("CommandsArray"))
			{
				Visit(TEXT("CaseCommand"), Field.Value, Field.Content, Previous);
			}
		}
	}

	static FString Peer(const FString& File, const FString& Name)
	{
		if (Name.IsEmpty() || Name.Contains(TEXT(":")) || Name.Contains(TEXT("/")) || Name.Contains(TEXT("\\"))) { return {}; }
		const FString Folder = FPaths::GetPath(File);
		return Folder.IsEmpty() ? Name : Folder / Name;
	}

	struct FPreviewMetadata
	{
		FString Base;
		TMap<FString, FReferenceSite> Bindings;
	};
}

namespace UE::DreamSkill::Compiler
{
	void FReferenceIndex::AddCompanions(const TMap<FString, FString>& Files, const TMap<FString, FReferenceSite>& Roots)
	{
		using namespace RefIndex;
		TMap<FString, FPreviewMetadata> Profiles;
		for (const auto& Pair : Files)
		{
			const FString File = Relative(Pair.Key);
			const bool bProfile = File.EndsWith(TEXT(".preview.json"));
			if (!bProfile && !File.EndsWith(TEXT(".loadouts.json"))) { continue; }
			TArray<FSidecarField> Fields;
			if (!Properties(File, Pair.Value, Fields)) { continue; }
			auto Declare = [&](const TCHAR* Kind, const FString& Name, const FReferenceSite& Definition)
			{
				References.Add(FSourceReference{Kind, Name, Definition, Definition, {}, true});
			};
			if (bProfile)
			{
				auto& Profile = Profiles.Add(File);
				const FReferenceSite Header{File, 1, 1, 1};
				Declare(TEXT("Profile"), FPaths::GetCleanFilename(File), Header);
				const FString Entry = File.LeftChop(13) + TEXT(".dsks");
				if (const auto* Set = Roots.Find(Entry))
				{
					References.Add(FSourceReference{TEXT("Preview"), File, Header, *Set, Entry, false});
				}
				for (const auto& F : Fields)
				{
					if (F.Owners.Num() == 1 && F.Key == TEXT("Base") && F.Type == EJsonNotation::String)
					{
						Profile.Base = Peer(File, F.Value);
						References.Add(FSourceReference{TEXT("PreviewBase"), F.Value, {Profile.Base, 1, 1, 1}, F.Content, {}, false});
					}
					if (F.Owners.Num() == 2 && F.Owners[1] == TEXT("Resources"))
					{
						Profile.Bindings.Add(F.Key.ToLower(), F.Type == EJsonNotation::String ? F.Name : FReferenceSite());
						if (F.Type == EJsonNotation::String) { Declare(TEXT("Binding"), F.Key, F.Name); }
					}
					if (F.Type == EJsonNotation::String && F.Value.StartsWith(TEXT("/")))
					{
						References.Add(FSourceReference{TEXT("Asset"), F.Value, {}, F.Content, {}, false});
					}
				}
				continue;
			}

			TMap<FString, FReferenceSite> Characters, Weapons;
			for (const auto& F : Fields)
			{
				if (F.Owners.Num() != 2 || F.Type != EJsonNotation::ObjectStart) { continue; }
				const FString& Group = F.Owners[1];
				if (Group == TEXT("Loadouts"))
				{
					const FString Set = Peer(File, F.Key + TEXT(".dsks"));
					if (Set.IsEmpty()) { continue; }
					Impacts.FindOrAdd(File).Add(Set);
					Declare(TEXT("Loadout"), F.Key, F.Name);
					References.Add(FSourceReference{TEXT("GeneratedSet"), F.Key, Roots.FindRef(Set), F.Name, Set, false});
				}
				if (Group == TEXT("Weapons") || Group == TEXT("Characters"))
				{
					const bool bWeapon = Group == TEXT("Weapons");
					(bWeapon ? Weapons : Characters).Add(F.Key, F.Name);
					Declare(bWeapon ? TEXT("Weapon") : TEXT("Character"), F.Key, F.Name);
				}
			}
			for (const auto& F : Fields)
			{
				if (F.Owners.Num() < 3 || F.Type != EJsonNotation::String) { continue; }
				const auto& Section = F.Owners[1];
				const bool bOutput = Section == TEXT("Loadouts");
				const FString Set = bOutput ? Peer(File, F.Owners[2] + TEXT(".dsks")) : FString();
				auto Link = [&](const TCHAR* Kind, const FReferenceSite& Definition)
				{
					References.Add(FSourceReference{Kind, F.Value, Definition, F.Content, Set, false});
				};
				if (F.Owners.Num() == 3)
				{
					if (bOutput && F.Key == TEXT("Character")) { Link(TEXT("Character"), Characters.FindRef(F.Value)); }
					if (bOutput && F.Key == TEXT("Tree")) { Link(TEXT("Tree"), Roots.FindRef(Peer(File, F.Value))); }
					if (Section == TEXT("Characters") && F.Key == TEXT("Base"))
					{
						Link(TEXT("Base"), Roots.FindRef(Peer(File, F.Value + TEXT(".dsks"))));
					}
				}
				if (F.Owners.Num() != 4) { continue; }
				const auto& Field = F.Owners[3];
				if (bOutput && Field == TEXT("WeaponsArray")) { Link(TEXT("Weapon"), Weapons.FindRef(F.Value)); }
				if ((bOutput && Field == TEXT("Overrides")) ||
					((Section == TEXT("Characters") || Section == TEXT("Weapons")) && Field == TEXT("Skills")))
				{
					Link(TEXT("Skill"), Roots.FindRef(Peer(File, F.Value + TEXT(".dsk"))));
				}
			}
		}

		for (const auto& Pair : Roots)
		{
			if (!Pair.Key.EndsWith(TEXT(".dsks"))) { continue; }
			FString Current = FPaths::ChangeExtension(Pair.Key, TEXT("preview.json"));
			for (int32 I = 0; I < 64 && !Current.IsEmpty(); ++I)
			{
				const auto* Profile = Profiles.Find(Current);
				if (I == 0 && !Profile) { break; }
				auto& Affected = Impacts.FindOrAdd(Current);
				if (Affected.Contains(Pair.Key)) { break; }
				Affected.Add(Pair.Key);
				if (!Profile) { break; }
				Current = Profile->Base;
			}
		}
		for (auto& Row : References)
		{
			if (Row.Kind != TEXT("Binding") || Row.Set.IsEmpty() || !Row.Definition.File.IsEmpty()) { continue; }
			FString Current = FPaths::ChangeExtension(Row.Set, TEXT("preview.json"));
			for (int32 I = 0; I < 64 && !Current.IsEmpty(); ++I)
			{
				const auto* Profile = Profiles.Find(Current);
				if (!Profile) { break; }
				if (const auto* Binding = Profile->Bindings.Find(Row.Symbol.ToLower()))
				{
					Row.Definition = *Binding;
					break; // Explicit null clears an inherited binding.
				}
				Current = Profile->Base;
			}
		}
	}
}
