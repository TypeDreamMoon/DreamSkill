// Copyright DreamMoon. All Rights Reserved.

#include "DskAssembly.h"

#include "DskExpand.h"
#include "DskLower.h"
#include "DskRouteLink.h"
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
		if (!FFileHelper::LoadFileToString(Source, *Path))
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
			for (auto& D : Diagnostics) { Issues.Add(FIssue{ Path, MoveTemp(D) }); }
			return false;
		}
		const FNode& Header = Doc.Nodes[Doc.Root];
		if (Header.Name != FPaths::GetBaseFilename(Path))
		{
			return Fail(Issues, Doc, Header, TEXT("DSK1101"), TEXT("The declaration ID must match the source filename."));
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

	void FInput::Finish(FCompiledSet& Out) const
	{
		for (auto& Pair : Out.Slots)
		{
			for (auto& Action : Pair.Value.Actions)
			{
				const FString Prefix = Out.SetId.ToString() / Pair.Key.ToString() / Pair.Value.SkillId.ToString() / Action.Id.ToString();
				Action.StableId = Stable(Prefix);
				TMap<FString, int32> Occurrences;
				for (auto& Clip : Action.Clips)
				{
					// Anonymous clips are ordinal only among same-track, same-verb clips.
					const FString Key = Clip.Track.ToString() / Clip.Verb.ToString();
					Clip.StableId = Stable(Prefix / Key / FString::FromInt(Occurrences.FindOrAdd(Key)++));
				}
				for (auto& Edge : Action.Transitions) { Edge.SourceFile = Relative(Edge.SourceFile); }
			}
		}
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
		Feed(TEXT("DreamSkill/IR/1"));
		for (const FString& File : Files)
		{
			const FString Name = Relative(File);
			Out.Dependencies.Add(Name);
			Feed(Name);
			Feed(Texts.FindChecked(File));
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
		Issues.Reset();
		Assembly::FInput Input;
		Input.Root = FPaths::GetPath(FPaths::ConvertRelativePathToFull(SetFile));
		FString Path;
		if (!Input.Read(FPaths::GetCleanFilename(SetFile), TEXT("dsks"), Path, Issues) || !Input.Load(Path, Issues)) { return false; }

		FCompiledSet Candidate;
		Candidate.SourceFile = Input.Relative(Path);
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
			for (auto& Action : Def.Actions)
			{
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
			Candidate.Tree = FName(*External.Name);
		}
		if (!LinkRoutes(Set, Routes, External, Candidate.Slots, Candidate.Routes, Issues)) { return false; }
		if (!Issues.IsEmpty()) { return false; }
		Input.Finish(Candidate);
		Out = MoveTemp(Candidate);
		return true;
	}
}
