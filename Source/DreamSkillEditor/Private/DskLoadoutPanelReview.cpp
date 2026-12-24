// Copyright DreamMoon. All Rights Reserved.

#include "DskLoadoutPanelModel.h"
#include "DskWorkspace.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Editor::Armory
{
	static FString Describe(const TArray<Compiler::FIssue>& Issues)
	{
		TArray<FString> Lines;
		for (const auto& Issue : Issues)
		{
			const auto& D = Issue.Diagnostic;
			Lines.Add(FString::Printf(TEXT("%s  %s:%d  %s"), *D.Code, *FPaths::GetCleanFilename(Issue.File), D.Span.Line, *D.Message));
			if (Lines.Num() == 10) { break; }
		}
		return Lines.Num() ? FString::Join(Lines, TEXT("\n")) : FString(TEXT("清单预检失败。"));
	}

	// Managed outputs have an owner stamp and deterministic, unique member lines.
	// Compare against the same snapshot used for compilation, never a later read.
	static FString Difference(const FString& Before, const FString& After)
	{
		auto Lines = [](const FString& Source)
		{
			TArray<FString> Text;
			Source.ParseIntoArrayLines(Text);
			TSet<FString> Result;
			for (auto& Row : Text)
			{
				Row.TrimStartAndEndInline();
				if (!Row.IsEmpty() && !Row.StartsWith(TEXT("//"))) { Result.Add(MoveTemp(Row)); }
			}
			return Result;
		};
		const auto Old = Lines(Before);
		const auto New = Lines(After);
		TArray<FString> Changes;
		auto Collect = [&Changes](const auto& A, const auto& B, const TCHAR* Prefix)
		{
			for (const auto& Line : A)
			{
				const auto* Found = B.Find(Line);
				if (!Found || !Found->Equals(Line)) { Changes.Add(FString(Prefix) + Line); }
			}
		};
		Collect(Old, New, TEXT("-   "));
		Collect(New, Old, TEXT("+   "));
		return FString::Join(Changes, TEXT("\n"));
	}

	bool FDraft::Preview(const FWorkspace& Doc, FString& Error)
	{
		bReady = false;
		Plan = {};
		Differences.Reset();
		Error.Reset();
		if (!Current(Doc, Error)) { return false; }
		Reviewed = Encode();
		if (FTCHARToUTF8(*Reviewed).Length() > 1024 * 1024 - (bBom ? 3 : 0))
		{
			Error = TEXT("清单超过 1 MiB，请拆分为更小的清单。"); return false;
		}
		TArray<Compiler::FIssue> Issues;
		TMap<FString, FString> Prior;
		if (!Compiler::PlanLoadoutsDraft(File, [this, &Prior](const FString& Path, FString& Out)
			{
				if (Path == File) { Out = Reviewed; return true; }
				if (!FFileHelper::LoadFileToString(Out, *Path)) { return false; }
				if (Path.EndsWith(TEXT(".dsks"))) { Prior.Add(Path, Out); }
				return true;
			}, Plan, Issues))
		{
			Error = Describe(Issues);
			return false;
		}
		const auto WorkspaceFiles = Doc.Files();
		for (const auto& Out : Plan.Outputs)
		{
			if (Out.Status == Compiler::ELoadoutStatus::Update)
			{
				Differences.Add(Out.Id, Difference(Prior.FindRef(Out.Path), Out.Source));
			}
			if (Out.Status != Compiler::ELoadoutStatus::Current && WorkspaceFiles.Contains(FPaths::GetCleanFilename(Out.Path)))
			{
				Error = TEXT("生成结果将替换工作区中打开的文件。请从基底技能集开始制作  ·  ") + Out.Base + TEXT(".dsks");
				return false;
			}
		}
		bReady = true;
		return true;
	}

	FString FDraft::Overview() const
	{
		int32 Added = 0, Updated = 0, Same = 0;
		for (const auto& Out : Plan.Outputs)
		{
			Added += Out.Status == Compiler::ELoadoutStatus::New;
			Updated += Out.Status == Compiler::ELoadoutStatus::Update;
			Same += Out.Status == Compiler::ELoadoutStatus::Current;
		}
		return FString::Printf(TEXT("新增 %d   ·   更新 %d   ·   不变 %d"), Added, Updated, Same);
	}

	bool FDraft::Commit(const FWorkspace& Doc, FString& Message)
	{
		Message.Reset();
		const bool bApproved = bReady && Reviewed.Equals(Encode(), ESearchCase::CaseSensitive);
		bReady = false;
		if (!bApproved) { Message = TEXT("请先预检当前清单。"); return false; }
		if (!Current(Doc, Message)) { return false; }

		// The compiler revalidates its entire read set, including the manifest itself.
		// Keep the original until every generated set has been installed successfully.
		auto& Disk = FPlatformFileManager::Get().GetPlatformFile();
		const FString Temp = File + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString Backup = Temp + TEXT(".original");
		const bool bSave = bDirty && (!bExisting || !Reviewed.Equals(Original, ESearchCase::CaseSensitive));
		auto Restore = [&]
		{
			if (bExisting && bSave && (Disk.FileExists(*File) || !Disk.MoveFile(*File, *Backup)))
			{
				Message += TEXT("\n原文件保留在  ") + Backup;
			}
		};
		if (bSave)
		{
			const auto Format = bBom ? FFileHelper::EEncodingOptions::ForceUTF8 : FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM;
			if ((bExisting && Disk.IsReadOnly(*File)) || Disk.IsSymlink(*File) == ESymlinkResult::Symlink ||
				!FFileHelper::SaveStringToFile(Reviewed, *Temp, Format, &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
			{
				Message = TEXT("清单只读、为链接或暂存失败。"); return false;
			}
			if (bExisting && !Disk.MoveFile(*Backup, *File))
			{
				Disk.DeleteFile(*Temp);
				Message = TEXT("清单已移动或占用，无法暂存原件。"); return false;
			}
			const bool bOldMatches = !bExisting || Matches(Backup, Original);
			if (!bOldMatches || Disk.FileExists(*File) || !Disk.MoveFile(*File, *Temp))
			{
				Message = TEXT("清单在保存过程中发生变化或安装失败。");
				Restore();
				Disk.DeleteFile(*Temp);
				return false;
			}
		}

		TArray<Compiler::FIssue> Issues;
		if (!Compiler::WriteLoadouts(Plan, Issues))
		{
			Message = Describe(Issues);
			if (bSave)
			{
				// Retire only the exact bytes installed by this operation. Never delete a concurrent writer's edits.
				if (Disk.MoveFile(*Temp, *File))
				{
					if (Matches(Temp, Reviewed))
					{
						if (!Disk.DeleteFile(*Temp)) { Message += TEXT("\n暂存文件保留在  ") + Temp; }
					}
					else if (Disk.FileExists(*File) || !Disk.MoveFile(*File, *Temp))
					{
						Message += TEXT("\n外部修改保留在  ") + Temp;
					}
				}
				else { Message += TEXT("\n无法移除已安装的清单，请核对磁盘状态。"); }
				Restore();
			}
			return false;
		}
		Message = TEXT("已生成技能套装  ·  ") + Overview();
		if (!Issues.IsEmpty()) { Message += TEXT("\n") + Describe(Issues); }
		if (bSave && bExisting && (!Matches(Backup, Original) || !Disk.DeleteFile(*Backup))) { Message += TEXT("\n旧清单备份保留在  ") + Backup; }
		Original = Reviewed;
		bDirty = false;
		bExisting = true;
		return true;
	}
}
