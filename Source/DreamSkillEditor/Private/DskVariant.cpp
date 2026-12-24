// Copyright DreamMoon. All Rights Reserved.

#include "DskVariant.h"

#include "DskExpand.h"
#include "Algo/AnyOf.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "DskPreviewProfile.h"
#include "DskSkillTransfer.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Serialization/Archive.h"

namespace UE::DreamSkill::Editor::Variants
{
	static FString FirstError(const TArray<Compiler::FIssue>& Issues)
	{
		if (Issues.IsEmpty()) { return TEXT("派生后的技能集无法通过编译。"); }
		const auto& Issue = Issues[0];
		const auto& D = Issue.Diagnostic;
		return FString::Printf(TEXT("%s    %s (%d, %d)    %s"), *D.Code, *FPaths::GetCleanFilename(Issue.File),
			D.Span.Line, D.Span.Column, *D.Message);
	}

	static bool Plain(const FString& Path)
	{
		auto& FS = FPlatformFileManager::Get().GetPlatformFile();
		for (FString File = Path; !File.IsEmpty();)
		{
			if (FS.IsSymlink(*File) == ESymlinkResult::Symlink) { return false; }
			FString Next = FPaths::GetPath(File);
			if (Next == File) { break; }
			File = MoveTemp(Next);
		}
		return true;
	}

	bool FCatalog::Matches(const FWorkspace& Doc) const
	{
		return Slot != NAME_None && Doc.Valid() && Doc.SessionId() == Session && Doc.Set().Fingerprint == Fingerprint;
	}

	bool FCatalog::Inspect(const FWorkspace& Doc, FName State, FString& Error)
	{
		*this = {};
		Error.Reset();
		FString SlotText, ActionText;
		if (!Doc.Valid() || !State.ToString().Split(TEXT("."), &SlotText, &ActionText) || !Doc.FindAction(State))
		{
			Error = TEXT("请先在技能列表中选择一个有效动作。");
			return false;
		}
		const auto& Binding = Doc.Set().Slots.FindChecked(FName(*SlotText));
		TMap<FString, Lang::FDocument> Sources;
		FString SkillPath;
		for (const FString& Name : Doc.Set().Dependencies)
		{
			if (!Name.EndsWith(TEXT(".dsk")) && !Name.EndsWith(TEXT(".dskl"))) { continue; }
			const FString Path = Doc.Root() / Name;
			auto& Parsed = Sources.Add(Path);
			TArray<Lang::FDiagnostic> Problems;
			if (!Lang::Parse(Doc.Draft(Name), Parsed, Problems, Path))
			{
				Error = TEXT("无法定位已编译的声明  ") + Name;
				return false;
			}
			const auto& Root = Parsed.Nodes[Parsed.Root];
			if (Root.Kind == Lang::ENodeKind::Skill && FName(*Root.Name) == Binding.SkillId) { SkillPath = Path; }
		}
		Lang::FDocument Effective;
		TArray<Compiler::FIssue> Issues;
		if (!Compiler::Expand(Sources, SkillPath, Effective, Issues)) { Error = FirstError(Issues); return false; }

		Parent = FPaths::GetBaseFilename(SkillPath);
		BaseSet = FPaths::GetBaseFilename(Doc.EntryFile());
		Slot = FName(*SlotText);
		Action = FName(*ActionText);
		Fingerprint = Doc.Set().Fingerprint;
		Session = Doc.SessionId();
		for (int32 Index : Effective.Nodes[Effective.Root].Children)
		{
			const auto& Node = Effective.Nodes[Index];
			FMember& Member = Members.AddDefaulted_GetRef();
			Member.Kind = Node.Kind;
			Member.Name = Node.Name;
			Member.Label = Node.Keyword == Node.Name ? Node.Name : Node.Keyword + TEXT(" ") + Node.Name;
			Member.Source = FString::Printf(TEXT("%s:%d"), *FPaths::GetCleanFilename(Node.OriginFile), Node.OriginSpan.Line);
			if (!Node.DefinitionFile.IsEmpty())
			{
				Member.Source += FString::Printf(TEXT("  ←  %s:%d"), *FPaths::GetCleanFilename(Node.DefinitionFile), Node.DefinitionSpan.Line);
			}
			Member.Value = Effective.Slice(Node.Span).Replace(TEXT("\n    "), TEXT("\n"));
		}
		return true;
	}

	// Keep derived IDs portable even when authoring on a case-sensitive file system.
	static bool SafeId(const FString& Id)
	{
		TArray<Lang::FToken> Tokens;
		TArray<Lang::FDiagnostic> Issues;
		if (Id.IsEmpty() || Id.Len() > 64 || !FPaths::ValidatePath(Id) ||
			!Lang::Tokenize(Id, Tokens, Issues) || Tokens.Num() != 2 || !Tokens[0].Is(Lang::ETokenKind::Identifier)) { return false; }
		const FString Upper = Id.ToUpper();
		if (Upper == TEXT("NONE") || Upper == TEXT("AUX") || Upper == TEXT("NUL") || Upper == TEXT("PRN") || Upper == TEXT("CON")) { return false; }
		return !(Upper.Len() == 4 && (Upper.StartsWith(TEXT("COM")) || Upper.StartsWith(TEXT("LPT"))) && FChar::IsDigit(Upper[3]));
	}

	static bool NamesFree(const FString& Root, const FString& Skill, const FString& Set, FString& Error)
	{
		if (!SafeId(Skill) || !SafeId(Set) || Skill.Equals(Set, ESearchCase::IgnoreCase))
		{
			Error = TEXT("请输入两个不同的有效标识符，最长 64 个字符，不含路径或扩展名。");
			return false;
		}
		const FString Entry = Root / (Set + TEXT(".dsks"));
		TArray<FString> Existing;
		IFileManager::Get().FindFiles(Existing, *(Root / TEXT("*")), true, true);
		for (const auto& File : Existing)
		{
			if (File.EndsWith(TEXT(".loadouts.json")))
			{
				const FString Manifest = Root / File;
				TSharedPtr<FJsonObject> Recipe;
				const TSharedPtr<FJsonObject>* Loadouts = nullptr;
				FString Source;
				if (!Plain(Manifest) || IFileManager::Get().FileSize(*Manifest) > 16 * 1024 * 1024 ||
					!FFileHelper::LoadFileToString(Source, *Manifest) ||
					!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Recipe) || !Recipe ||
					!Recipe->TryGetObjectField(TEXT("Loadouts"), Loadouts) || !Loadouts || !Loadouts->IsValid())
				{
					Error = TEXT("无法核验装配清单中的保留名称  ") + File;
					return false;
				}
				for (const auto& Pair : (*Loadouts)->Values)
				{
					const FString Reserved(*Pair.Key);
					if (Reserved == Set || Reserved == Skill)
					{
						Error = TEXT("名称已被装配清单保留  ") + File + TEXT("  ·  ") + Reserved;
						return false;
					}
				}
			}
			const FString Ext = FPaths::GetExtension(File);
			const FString Stem = FPaths::GetBaseFilename(File);
			if (((Ext == TEXT("dsk") || Ext == TEXT("dsks") || Ext == TEXT("dskl")) && (Stem == Skill || Stem == Set))
				|| File == FPaths::GetCleanFilename(FDskPreviewProfile::Path(Entry)) || File == FPaths::GetCleanFilename(Transfer::Sidecar(Entry)))
			{
				Error = TEXT("标识符或预览文件已存在，请改名  ") + File;
				return false;
			}
		}
		return true;
	}

	static bool Fresh(const FWorkspace& Doc, FString& Error)
	{
		if (!Doc.Valid() || Doc.Dirty()) { Error = TEXT("请先校验并保存当前技能集的全部修改。"); return false; }
		for (const FString& File : Doc.Set().Dependencies)
		{
			if (!Plain(Doc.Root() / File) || !Doc.MatchesDisk(File))
			{
				Error = TEXT("依赖发生变化或经过链接，请检查并重新打开  ") + File;
				return false;
			}
		}
		return true;
	}

	bool FPlan::CheckInputs(const FWorkspace& Doc, FString& Error) const
	{
		if (Doc.SessionId() != Session || Doc.Set().Fingerprint != BaseRevision)
		{
			Error = TEXT("当前技能集已变化，请重新预检。");
			return false;
		}
		if (!Fresh(Doc, Error)) { return false; }
		if (bCheckProfile)
		{
			FDskPreviewProfile Profile;
			FString Revision;
			if (!FDskPreviewProfile::Read(Doc.Root() / Doc.EntryFile(), Profile, Revision, Error)) { return false; }
			if (!ProfileRevision.Equals(Revision, ESearchCase::CaseSensitive) || Ancestors.Num() != Profile.Ancestors.Num() ||
				Algo::AnyOf(Ancestors, [&Profile](const auto& Pair)
				{
					const FString* Saved = Profile.Ancestors.Find(Pair.Key);
					return !Saved || !Saved->Equals(Pair.Value, ESearchCase::CaseSensitive);
				}))
			{
				Error = TEXT("角色预览配置已变化，请重新预检。");
				return false;
			}
		}
		return true;
	}

	static FString DescribeOverride(const FMember& Member, const FString& Block)
	{
		FString Review = TEXT("\n") + Member.Label + TEXT("    ·    ") + Member.Source + TEXT("\n");
		TArray<FString> Old, New;
		Member.Value.ParseIntoArrayLines(Old, false);
		Block.ParseIntoArrayLines(New, false);
		int32 First = 0, LastA = Old.Num(), LastB = New.Num();
		while (First < LastA && First < LastB && Old[First].Equals(New[First], ESearchCase::CaseSensitive)) { ++First; }
		while (LastA > First && LastB > First && Old[LastA - 1].Equals(New[LastB - 1], ESearchCase::CaseSensitive))
		{
			--LastA;
			--LastB;
		}
		if (LastA == First && LastB == First) { return Review + TEXT("  当前值相同。创建后此成员将独立于母版。\n"); }
		// Keep large replacements bounded here. The complete generated source follows the summary.
		auto Append = [&](const TArray<FString>& Lines, int32 Last, const TCHAR* Prefix)
		{
			for (int32 I = First; I < FMath::Min(Last, First + 4); ++I) { Review += Prefix + Lines[I].Left(180) + TEXT("\n"); }
			if (Last > First + 4) { Review += FString::Printf(TEXT("  … 另有 %d 行\n"), Last - First - 4); }
		};
		Append(Old, LastA, TEXT("- "));
		Append(New, LastB, TEXT("+ "));
		return Review;
	}

	bool FPlan::Prepare(const FWorkspace& Doc, const FCatalog& Base, const FRequest& Options, FString& Error)
	{
		*this = {};
		Error.Reset();
		if (!Base.Matches(Doc)) { Error = TEXT("请从当前动作重新读取母版。"); return false; }
		if (!Fresh(Doc, Error) || !NamesFree(Doc.Root(), Options.SkillId, Options.SetId, Error)) { return false; }
		Session = Doc.SessionId();
		BaseRevision = Doc.Set().Fingerprint;
		SkillFile = Options.SkillId + TEXT(".dsk");
		SetFile = Options.SetId + TEXT(".dsks");
		Skill = TEXT("Skill ") + Options.SkillId + TEXT(" : ") + Base.Parent + TEXT("\n{\n");
		Summary = Base.Slot.ToString() + TEXT("    ·    ") + Base.Parent + TEXT("  →  ") + Options.SkillId + TEXT("\n");
		TArray<const FMember*> Edited;
		for (const auto& Member : Base.Members)
		{
			if (const auto* Edit = Options.Replacements.Find(Member.Name))
			{
				const FString Block = Edit->TrimStartAndEnd().Replace(TEXT("\r\n"), TEXT("\n")).Replace(TEXT("\r"), TEXT("\n"));
				Skill += TEXT("    Override ") + Block.Replace(TEXT("\n"), TEXT("\n    ")) + TEXT("\n");
				Summary += DescribeOverride(Member, Block);
				Edited.Add(&Member);
			}
		}
		Skill += TEXT("}\n");
		Lang::FDocument Parsed;
		TArray<Lang::FDiagnostic> Diagnostics;
		if (!Lang::Parse(Skill, Parsed, Diagnostics, SkillFile))
		{
			Error = Diagnostics.IsEmpty() ? TEXT("覆盖语法不完整。") : FString::Printf(TEXT("%s (%d,%d)  %s"),
				*SkillFile, Diagnostics[0].Span.Line, Diagnostics[0].Span.Column, *Diagnostics[0].Message);
			return false;
		}
		const auto& Children = Parsed.Nodes[Parsed.Root].Children;
		if (Children.Num() != Edited.Num() || Edited.Num() != Options.Replacements.Num())
		{
			Error = TEXT("每个覆盖区只能包含一个完整的母版成员。");
			return false;
		}
		for (int32 I = 0; I < Edited.Num(); ++I)
		{
			const auto& Actual = Parsed.Nodes[Children[I]];
			if (!Actual.bOverride || Actual.Kind != Edited[I]->Kind || !Actual.Name.Equals(Edited[I]->Name, ESearchCase::CaseSensitive))
			{
				Error = TEXT("请保留成员类型和名称  ") + Edited[I]->Label;
				return false;
			}
		}

		// Override replaces the entire Skills group. Preserve every other slot, the route tree and input names.
		Set = TEXT("SkillSet ") + Options.SetId + TEXT(" : ") + Base.BaseSet + TEXT("\n{\n    Override Skills {\n");
		TArray<FName> Slots;
		Doc.Set().Slots.GetKeys(Slots);
		Slots.Sort(FNameLexicalLess());
		for (FName Key : Slots)
		{
			const FString Value = Key == Base.Slot ? Options.SkillId : Doc.Set().Slots.FindChecked(Key).SkillId.ToString();
			Set += TEXT("        ") + Key.ToString() + TEXT(" = ") + Value + TEXT("\n");
		}
		Set += TEXT("    }\n}\n");

		bCheckProfile = Options.bInheritPreview;
		if (bCheckProfile)
		{
			const FString Parent = Doc.Root() / Doc.EntryFile();
			FDskPreviewProfile Profile;
			if (!FDskPreviewProfile::Read(Parent, Profile, ProfileRevision, Error)) { return false; }
			Ancestors = Profile.Ancestors;
			if (!ProfileRevision.IsEmpty())
			{
				Preview = TEXT("{\n    \"Version\": 2,\n    \"Base\": \"") + FPaths::GetCleanFilename(FDskPreviewProfile::Path(Parent)) + TEXT("\"\n}\n");
				FDskPreviewProfile Resolved;
				if (!FDskPreviewProfile::FromBase(Doc.Root() / SetFile, FPaths::GetCleanFilename(FDskPreviewProfile::Path(Parent)),
					Resolved, Error)) { return false; }
			}
		}
		Compiler::FCompiledSet Compiled;
		TArray<Compiler::FIssue> Issues;
		const bool bOk = Compiler::CompileDraft(Doc.Root() / SetFile, [&](const FString& Path, FString& Text)
		{
			FString File = Path;
			if (!FPaths::MakePathRelativeTo(File, *(Doc.Root() + TEXT("/")))) { return false; }
			if (File == SkillFile) { Text = Skill; return true; }
			if (File == SetFile) { Text = Set; return true; }
			if (!Doc.Set().Dependencies.Contains(File)) { return false; }
			Text = Doc.Draft(File);
			return true;
		}, Compiled, Issues);
		if (!bOk) { Error = FirstError(Issues); return false; }
		if (Compiled.Slots.Num() != Slots.Num() || !Compiled.Slots.Contains(Base.Slot)
			|| Compiled.Slots[Base.Slot].SkillId != FName(*Options.SkillId))
		{
			Error = TEXT("编译结果与计划的装配不一致。");
			return false;
		}
		Fingerprint = Compiled.Fingerprint;
		return true;
	}

	bool FPlan::Install(const FWorkspace& Doc, FString& Path, FString& Error) const
	{
		Error.Reset();
		Path.Reset();
		if (!Ready()) { Error = TEXT("请先预检。"); return false; }
		if (!CheckInputs(Doc, Error) ||
			!NamesFree(Doc.Root(), FPaths::GetBaseFilename(SkillFile), FPaths::GetBaseFilename(SetFile), Error)) { return false; }

		struct FNewFile
		{
			FString Target, Temp;
			TArray<uint8> Bytes;
			bool bInstalled = false;

			bool Matches(const FString& Location) const
			{
				TArray<uint8> Actual;
				return FFileHelper::LoadFileToArray(Actual, *Location) && Actual == Bytes;
			}
		};

		const FString Entry = Doc.Root() / SetFile;
		TArray<FNewFile> Outputs;
		auto Add = [&](const FString& Target, const FString& Text)
		{
			FNewFile& File = Outputs.AddDefaulted_GetRef();
			File.Target = Target;
			const FTCHARToUTF8 UTF8(*Text);
			File.Bytes.Append(reinterpret_cast<const uint8*>(UTF8.Get()), UTF8.Length());
		};
		Add(Doc.Root() / SkillFile, Skill);
		if (!Preview.IsEmpty()) { Add(FDskPreviewProfile::Path(Entry), Preview); }
		Add(Entry, Set);

		IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
		const FString Suffix = TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
		const bool bSuccess = [&]
		{
			for (auto& File : Outputs)
			{
				const FString Staging = File.Target + Suffix;
				TUniquePtr<FArchive> Writer(IFileManager::Get().CreateFileWriter(*Staging, FILEWRITE_NoReplaceExisting));
				if (!Writer) { Error = TEXT("无法创建暂存文件  ") + Staging; return false; }
				File.Temp = Staging;
				Writer->Serialize(File.Bytes.GetData(), File.Bytes.Num());
				if (!Writer->Close() || Writer->IsError() || Writer->IsCriticalError() || !File.Matches(Staging))
				{
					Error = TEXT("无法完成暂存  ") + File.Target;
					return false;
				}
			}
			// Never replace a user file. Commit the discoverable set last.
			if (!CheckInputs(Doc, Error)) { return false; }
			for (auto& File : Outputs)
			{
				if (!Plain(File.Target) || Disk.FileExists(*File.Target) || !Disk.MoveFile(*File.Target, *File.Temp))
				{
					Error = TEXT("无法创建文件，请检查新出现的重名文件或权限  ") + File.Target;
					return false;
				}
				File.bInstalled = true;
				File.Temp.Reset();
			}
			FWorkspace Reload;
			if (!Reload.Open(Entry, Error) || !Reload.Valid() || Reload.Set().Fingerprint != Fingerprint)
			{
				Error = TEXT("写入后的技能集与预检不一致，正在回滚。");
				return false;
			}
			if (!Preview.IsEmpty())
			{
				FDskPreviewProfile Profile;
				FString Revision;
				if (!FDskPreviewProfile::Read(Entry, Profile, Revision, Error) || Revision.IsEmpty()) { return false; }
			}
			if (!CheckInputs(Doc, Error)) { return false; }
			for (const auto& File : Outputs)
			{
				if (!File.Matches(File.Target)) { Error = TEXT("写入时检测到外部修改  ") + File.Target; return false; }
			}
			return true;
		}();

		if (!bSuccess)
		{
			for (int32 I = Outputs.Num() - 1; I >= 0; --I)
			{
				const auto& File = Outputs[I];
				if (!File.Temp.IsEmpty() && !Disk.DeleteFile(*File.Temp)) { Error += TEXT("\n请检查暂存文件  ") + File.Temp; }
				if (File.bInstalled && (!Plain(File.Target) || !File.Matches(File.Target) || !Disk.DeleteFile(*File.Target)))
				{
					Error += TEXT("\n文件被占用或外部修改，已保留  ") + File.Target;
				}
			}
			return false;
		}
		Path = Entry;
		return true;
	}
}
