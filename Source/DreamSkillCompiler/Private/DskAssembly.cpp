// Copyright DreamMoon. All Rights Reserved.

#include "DskAssembly.h"

#include "DskExpand.h"
#include "DskLower.h"
#include "DskRouteLink.h"
#include "Algo/BinarySearch.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"

namespace UE::DreamSkill::Compiler
{
	bool Fail(TArray<FIssue>& Issues, const Lang::FDocument& Doc, const Lang::FNode& Node, const TCHAR* Code, FString Message)
	{
		if (!Node.DefinitionFile.IsEmpty())
		{
			Message += FString::Printf(TEXT(" (definition %s:%d)"), *Node.DefinitionFile, Node.DefinitionSpan.Line);
		}
		const bool bMapped = !Node.OriginFile.IsEmpty();
		Issues.Add(FIssue{ bMapped ? Node.OriginFile : Doc.FilePath,
			{ Code, MoveTemp(Message), bMapped ? Node.OriginSpan : Node.Span } });
		return false;
	}
}

namespace UE::DreamSkill::Compiler::Assembly
{
	using namespace Lang;

	static bool Problem(TArray<FIssue>& Issues, const FString& File, const TCHAR* Code, FString Message)
	{
		Issues.Add(FIssue{ File, { Code, MoveTemp(Message), {} } });
		return false;
	}

	FString FInput::Relative(const FString& Path) const
	{
		if (Path.IsEmpty() || FPaths::IsRelative(Path)) { return Path; }
		FString Name = Path;
		FPaths::MakePathRelativeTo(Name, *(Root + TEXT("/")));
		return Name;
	}

	bool FInput::Read(const FString& File, const FString& Extension, FString& Path, TArray<FIssue>& Issues)
	{
		if (!FPaths::IsRelative(File) || File.Contains(TEXT(":")) || FPaths::GetExtension(File).ToLower() != Extension)
		{
			return Problem(Issues, File, TEXT("DSK1102"), FString::Printf(TEXT("Expected a relative .%s file."), *Extension));
		}
		Path = FPaths::ConvertRelativePathToFull(Root, File);
		FPaths::NormalizeFilename(Path);
		if (!FPaths::IsUnderDirectory(Path, Root))
		{
			return Problem(Issues, File, TEXT("DSK1102"), TEXT("Reference escapes the set source directory."));
		}
		if (Texts.Contains(Path)) { return true; }
		FString Source;
		if (!ReadText(Path, Source))
		{
			return Problem(Issues, Path, TEXT("DSK1103"), TEXT("Referenced file could not be read."));
		}
		Texts.Add(Path, MoveTemp(Source));
		return true;
	}

	// Index only the dependency closure. An unrelated draft must not block a valid set.
	bool FInput::Load(const FString& Path, TArray<FIssue>& Issues, int32 Depth)
	{
		if (Sources.Contains(Path)) { return true; }
		if (Depth > 64) { return Problem(Issues, Path, TEXT("DSK1104"), TEXT("Source nesting exceeds 64 levels.")); }
		FDocument Doc;
		TArray<FDiagnostic> Diagnostics;
		if (!Parse(Texts.FindChecked(Path), Doc, Diagnostics, Path))
		{
			// The expression parser can reject a malformed option before adding its field
			// to the tree. Keep its precise token span and add the enclosing role name.
			const FNode* Roles = Doc.Nodes.FindByPredicate([](const FNode& Node)
			{
				return Node.Kind == ENodeKind::Group && Node.Name == TEXT("Roles") && Node.Span.End() == Node.HeaderSpan.End();
			});
			for (auto& D : Diagnostics)
			{
				if (Roles)
				{
					const FToken* Name = Doc.Tokens.FindByPredicate([&](const FToken& Token)
					{
						return Token.Span.Line == D.Span.Line && Token.Span.Offset >= Roles->HeaderSpan.End()
							&& Token.Span.Offset <= D.Span.Offset && Token.Is(ETokenKind::Identifier);
					});
					if (Name) { D.Message = FString::Printf(TEXT("Role '%s': %s"), *Name->Text, *D.Message); }
				}
				Issues.Add(FIssue{ Path, MoveTemp(D) });
			}
			return false;
		}
		const FNode& Header = Doc.Nodes[Doc.Root];
		const FString ExtName = FPaths::GetExtension(Path).ToLower();
		const ENodeKind Expected = ExtName == TEXT("dsks") ? ENodeKind::SkillSet :
			ExtName == TEXT("dskl") ? ENodeKind::Library : ENodeKind::Skill;
		if (Header.Kind != Expected || Header.Name.Len() >= NAME_SIZE || Header.Name != FPaths::GetBaseFilename(Path))
		{
			return Fail(Issues, Doc, Header, TEXT("DSK1101"), TEXT("Declaration kind and ID must match the source filename."));
		}
		const FName Id(*Header.Name);
		if (Id.IsNone() || Paths.Contains(Id))
		{
			return Fail(Issues, Doc, Header, TEXT("DSK1101"), TEXT("Empty or duplicate document ID: ") + Header.Name);
		}
		Paths.Add(Id, Path);
		TArray<FString> Children;
		const FString Folder = FPaths::GetPath(Relative(Path));
		for (int32 Index : Doc.Imports)
		{
			const auto& Node = Doc.Nodes[Index];
			FString Child;
			if (!FPaths::IsRelative(Node.ImportPath) || !Read(Folder / Node.ImportPath, TEXT("dskl"), Child, Issues))
			{
				return Fail(Issues, Doc, Node, TEXT("DSK1103"), TEXT("Invalid import: ") + Node.ImportPath);
			}
			Children.Add(Child);
		}
		if (!Header.Base.IsEmpty())
		{
			FString Base;
			const FString Ext = FPaths::GetExtension(Path).ToLower();
			if (!Read(Folder / (Header.Base + TEXT(".") + Ext), Ext, Base, Issues)) { return false; }
			Children.Add(Base);
		}
		Sources.Add(Path, MoveTemp(Doc));
		for (const FString& Child : Children) { if (!Load(Child, Issues, Depth + 1)) { return false; } }
		return true;
	}

	static FGuid Stable(const FString& Key)
	{
		return FGuid::NewDeterministicGuid(Key.ToLower());
	}

	void FInput::IndexAction(FName Slot, FDreamSkillAction& Action, FCompiledSet& Out) const
	{
		const FString Prefix = Out.SetId.ToString() / Slot.ToString() / Out.Slots.FindChecked(Slot).SkillId.ToString() / Action.Id.ToString();
		Action.StableId = Stable(Prefix);
		TMap<FString, int32> Occurrences;
		for (auto& Clip : Action.Clips)
		{
			// Anonymous clips are ordinal only among same-track, same-verb clips.
			const FString Key = Clip.Track.ToString() / Clip.Verb.ToString();
			Clip.StableId = Stable(Prefix / Key / FString::FromInt(Occurrences.FindOrAdd(Key)++));
		}
		for (auto& Edge : Action.Transitions) { Edge.SourceFile = Relative(Edge.SourceFile); }
		for (auto& Pair : Action.RoleDeclarations) { Pair.Value.SourceFile = Relative(Pair.Value.SourceFile); }
	}

	void FInput::IndexRig(const FDocument& Doc, const FNode& Rig, FName Slot, FName Action, FCompiledSet& Out) const
	{
		const FString Prefix = Slot.ToString() + TEXT(".") + Action.ToString() + TEXT(".");
		bool bShared = false;
		for (const auto& Binding : Bindings)
		{
			if (Binding.Key != Slot && Binding.Value == Doc.Nodes[Doc.Root].Name) { bShared = true; break; }
		}
		const auto* Original = Sources.Find(Doc.FilePath);
		for (int32 Child : Rig.Children)
		{
			const auto& Keys = Doc.Nodes[Child];
			if (Keys.Kind != ENodeKind::Group || Keys.Name != TEXT("Keys")) { continue; }
			for (int32 Index : Keys.Children)
			{
				const auto& Key = Doc.Nodes[Index];
				auto& Mapping = Out.CameraKeySources.Add(Prefix + Key.Name);
				Mapping.File = Relative(Key.OriginFile);
				Mapping.Site = Key.OriginSpan;
				Mapping.DefinitionFile = Relative(Key.DefinitionFile);
				Mapping.Definition = Key.DefinitionSpan;
				if (!Original || bShared || !Mapping.DefinitionFile.IsEmpty() || Key.OriginFile != Doc.FilePath) { continue; }

				// Expanded text can have different indentation, line endings and constant lengths.
				// Locate the authored block by provenance and take all offsets from the original tree.
				const int32 Raw = Algo::LowerBoundBy(Original->Nodes, Mapping.Site.Offset, [](const FNode& N) { return N.Span.Offset; });
				if (!Original->Nodes.IsValidIndex(Raw)) { continue; }
				const FNode& Block = Original->Nodes[Raw];
				if (Block.Kind != ENodeKind::Group || Block.Span.Offset != Mapping.Site.Offset || Block.Name != Key.Name) { continue; }
				for (int32 FieldIndex : Block.Children)
				{
					const auto& Field = Original->Nodes[FieldIndex];
					Mapping.Values.Add(FName(*Field.Name), Field.ValueSpan);
				}
				Mapping.bReadOnly = Key.Children.ContainsByPredicate([&](int32 FieldIndex)
				{
					return !Doc.Nodes[FieldIndex].DefinitionFile.IsEmpty();
				});
			}
		}
	}

	void FInput::Finish(FCompiledSet& Out) const
	{
		for (auto& Pair : Out.RoleDeclarations) { Pair.Value.SourceFile = Relative(Pair.Value.SourceFile); }
		for (auto& Route : Out.Routes)
		{
			Route.StableId = Stable(Out.SetId.ToString() / Route.From.ToString() / Route.Edge.Id.ToString());
			Route.Edge.SourceFile = Relative(Route.Edge.SourceFile);
		}

		TArray<FString> Files;
		Texts.GetKeys(Files);
		Files.Sort();
		FSHA1 Hash;
		auto Feed = [&Hash](const FString& Value)
		{
			const FTCHARToUTF8 Bytes(*Value);
			const uint32 Length = Bytes.Length();
			Hash.Update(reinterpret_cast<const uint8*>(&Length), sizeof(Length));
			Hash.Update(reinterpret_cast<const uint8*>(Bytes.Get()), Length);
		};
		Feed(TEXT("DreamSkill/IR/2"));
		for (const FString& File : Files)
		{
			const FString Name = Relative(File);
			Out.Dependencies.Add(Name);
			Feed(Name);
			Feed(Texts.FindChecked(File));
		}
		// Providers can change defaults without editing a source file. Include the resulting
		// cooked values, in a stable order, and keep legacy fingerprints for sets without Tracks.
		TArray<FName> Slots;
		Out.Slots.GetKeys(Slots);
		Slots.Sort(FNameLexicalLess());
		for (const FName Slot : Slots)
		{
			for (const FDreamSkillAction& Action : Out.Slots.FindChecked(Slot).Actions)
			{
				for (const FDreamSkillTrack& Track : Action.Tracks)
				{
					Feed(TEXT("DreamSkill/Track/1"));
					Feed(Slot.ToString().ToLower());
					Feed(Action.Id.ToString().ToLower());
					Feed(Track.Id.ToString().ToLower());
					Feed(Track.bOptional ? TEXT("1") : TEXT("0"));
					TArray<FName> Fields;
					Track.Params.GetKeys(Fields);
					Fields.Sort(FNameLexicalLess());
					Feed(FString::FromInt(Fields.Num()));
					for (const FName Field : Fields)
					{
						const auto& Value = Track.Params.FindChecked(Field);
						Feed(Field.ToString().ToLower());
						Feed(FString::FromInt(static_cast<int32>(Value.Type)));
						Feed(Value.ToSource());
					}
				}
			}
		}
		Hash.Final();
		FSHAHash Digest;
		Hash.GetHash(Digest.Hash);
		Out.Fingerprint = Digest.ToString();
		Out.DeferredBindings.Sort();
	}
}

namespace UE::DreamSkill::Compiler
{
	bool CompileSet(const FString& SetFile, FCompiledSet& Out, TArray<FIssue>& Issues)
	{
		return CompileDraft(SetFile, [](const FString& Path, FString& Text)
		{
			return FFileHelper::LoadFileToString(Text, *Path);
		}, Out, Issues);
	}

	bool CompileDraft(const FString& SetFile, TFunctionRef<bool(const FString&, FString&)> Read,
		FCompiledSet& Out, TArray<FIssue>& Issues)
	{
		Issues.Reset();
		Assembly::FInput Input(Read);
		Input.Root = FPaths::GetPath(FPaths::ConvertRelativePathToFull(SetFile));
		FString Path;
		if (!Input.Read(FPaths::GetCleanFilename(SetFile), TEXT("dsks"), Path, Issues) || !Input.Load(Path, Issues)) { return false; }

		FCompiledSet Candidate;
		// Source ownership must disambiguate two folders that both contain Rin.dsks.
		// Content identity below stays independent of the physical source root.
		const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		if (FPaths::IsUnderDirectory(Path, Project))
		{
			Candidate.SourceFile = Path;
			FPaths::MakePathRelativeTo(Candidate.SourceFile, *(Project + TEXT("/")));
		}
		else
		{
			Candidate.SourceFile = TEXT("External") / FGuid::NewDeterministicGuid(Input.Root).ToString() / Input.Relative(Path);
		}
		Lang::FDocument Set;
		if (!Expand(Input.Sources, Path, Set, Issues) || !Input.ReadSet(Set, Candidate, Issues)) { return false; }
		TArray<FName> Keys;
		Input.Bindings.GetKeys(Keys);
		Keys.Sort(FNameLexicalLess());
		for (const FName Slot : Keys)
		{
			FString File;
			if (!Input.Read(Input.Bindings[Slot] + TEXT(".dsk"), TEXT("dsk"), File, Issues) || !Input.Load(File, Issues)) { return false; }
			Lang::FDocument Expanded;
			if (!Expand(Input.Sources, File, Expanded, Issues)) { return false; }
			FDreamSkillDefinition& Def = Candidate.Slots.Add(Slot);
			if (!LowerSkill(Expanded, Candidate.FrameRate, Def, Issues)) { return false; }
			auto Defer = [&](FName Name)
			{
				if (!Name.IsNone()) { Candidate.DeferredBindings.AddUnique(Name.ToString()); }
			};
			Defer(Def.Ability);
			for (const auto& Hit : Def.Hits)
			{
				Defer(Hit.Effect);
				Defer(Hit.Socket);
				Defer(Hit.From);
				Defer(Hit.To);
			}
			for (const auto& Projectile : Def.Projectiles) { Defer(Projectile.Actor); Defer(Projectile.Effect); }
			for (const auto& Token : Expanded.Tokens)
			{
				if (!Token.Is(Lang::ETokenKind::Identifier)) { continue; }
				for (const TCHAR* Prefix : {TEXT("NS_"), TEXT("CS_"), TEXT("S_"), TEXT("GE_"), TEXT("BP_"), TEXT("DT_")})
				{
					if (Token.Text.StartsWith(Prefix)) { Candidate.DeferredBindings.AddUnique(Token.Text); break; }
				}
			}
			for (auto& Action : Def.Actions)
			{
				if (Slot.ToString().Len() + 1 + Action.Id.ToString().Len() >= NAME_SIZE)
				{
					return Fail(Issues, Expanded, Expanded.Nodes[Expanded.Root], TEXT("DSK1101"), TEXT("Action path is too long."));
				}
				for (const auto& Motion : Action.Motions) { Defer(Motion.Curve); }
				for (const auto& Effect : Action.Effects) { Defer(Effect.Asset); Defer(Effect.Socket); }
				Input.IndexAction(Slot, Action, Candidate);
				if (!Assembly::BindAction(Input, Expanded, Slot, Action, Candidate, Issues)) { return false; }
			}
		}
		Lang::FRouteDocument External;
		FString Routes;
		if (!Input.TreeFile.IsEmpty())
		{
			if (!Input.Read(Input.TreeFile, TEXT("dtr"), Routes, Issues)) { return false; }
			TArray<Lang::FDiagnostic> Diagnostics;
			if (!Lang::ParseRoutes(Input.Texts.FindChecked(Routes), External, Diagnostics))
			{
				for (auto& D : Diagnostics) { Issues.Add(FIssue{ Routes, MoveTemp(D) }); }
				return false;
			}
			if (External.Name.Len() >= NAME_SIZE)
			{
				return Assembly::Problem(Issues, Routes, TEXT("DSK1101"), TEXT("Tree name is too long."));
			}
			Candidate.Tree = FName(*External.Name);
		}
		if (!LinkRoutes(Set, Routes, External, Candidate.Slots, Candidate.Routes, Issues)) { return false; }
		if (!Issues.IsEmpty()) { return false; }
		for (const auto& Route : Candidate.Routes)
		{
			FString Trigger = Route.Edge.Trigger.ToString();
			if (!Trigger.StartsWith(TEXT("Input."))) { continue; }
			Trigger.RemoveFromEnd(TEXT(".Released"));
			if (!Candidate.Inputs.FindKey(FName(*Trigger)))
			{
				Issues.Add(FIssue{Route.Edge.SourceFile, {TEXT("DSK2101"), TEXT("Unmapped input: ") + Trigger,
					{0, 0, FMath::Max(Route.Edge.SourceLine, 1), 1}}});
				return false;
			}
		}
		Input.Finish(Candidate);
		Out = MoveTemp(Candidate);
		return true;
	}
}
