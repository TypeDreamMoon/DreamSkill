// Copyright DreamMoon. All Rights Reserved.

#include "DskLoadouts.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Compiler::Loadouts
{
	struct FChange
	{
		FString Target, Stage, Backup;
		TArray64<uint8> Before, After;
		bool bStaged = false;
		bool bBackedUp = false;
		bool bInstalled = false;
	};

	static bool SameBytes(const FString& Path, const TArray64<uint8>& Expected)
	{
		TArray64<uint8> Bytes;
		return IFileManager::Get().FileSize(*Path) == Expected.Num() &&
			FFileHelper::LoadFileToArray(Bytes, *Path) && Bytes == Expected;
	}

	static bool Refuse(TArray<FIssue>& Issues, const FString& File, FString Message)
	{
		Issues.Add(FIssue{File, {TEXT("DSK8110"), MoveTemp(Message), {}}});
		return false;
	}

	static bool Unoccupied(IPlatformFile& Disk, const FString& Path)
	{
		return !Disk.FileExists(*Path) && !Disk.DirectoryExists(*Path) && Disk.IsSymlink(*Path) != ESymlinkResult::Symlink;
	}

	static bool Matches(const FLoadoutPlan& A, const FLoadoutPlan& B, bool bInstalled)
	{
		if (A.Outputs.Num() != B.Outputs.Num() || A.Revision.IsEmpty() ||
			(!bInstalled && !A.Revision.Equals(B.Revision))) { return false; }
		for (int32 Index = 0; Index < A.Outputs.Num(); ++Index)
		{
			const auto& Desired = A.Outputs[Index];
			const auto& Actual = B.Outputs[Index];
			if (Actual.Status != (bInstalled ? ELoadoutStatus::Current : Desired.Status) ||
				!Desired.Path.Equals(Actual.Path) || !Desired.Source.Equals(Actual.Source) ||
				!Desired.Fingerprint.Equals(Actual.Fingerprint)) { return false; }
		}
		return true;
	}

	// Stages and backups live on the same volume as their targets. Never remove a target
	// modified by a concurrent editor. Keep its original next to it and report that path.
	static void Finish(IPlatformFile& Disk, TArray<FChange>& Changes, bool bSuccess, TArray<FIssue>& Issues)
	{
		for (int32 I = Changes.Num() - 1; I >= 0; --I)
		{
			FChange& Change = Changes[I];
			if (!bSuccess && Change.bInstalled)
			{
				if (SameBytes(Change.Target, Change.After) && Unoccupied(Disk, Change.Stage) &&
					Disk.MoveFile(*Change.Stage, *Change.Target))
				{
					Change.bStaged = true;
				}
				else { Refuse(Issues, Change.Target, TEXT("Cannot undo installation. Check for concurrent changes.")); }
			}
			if (Change.bBackedUp)
			{
				const bool bDone = bSuccess ? SameBytes(Change.Backup, Change.Before) && Disk.DeleteFile(*Change.Backup)
					: Unoccupied(Disk, Change.Target) && Disk.MoveFile(*Change.Target, *Change.Backup);
				if (!bDone) { Refuse(Issues, Change.Target, TEXT("Original retained at ") + Change.Backup); }
			}
			if (Change.bStaged && (!SameBytes(Change.Stage, Change.After) || !Disk.DeleteFile(*Change.Stage)))
			{
				Refuse(Issues, Change.Stage, TEXT("Unremoved staged file. Check for concurrent changes."));
			}
		}
	}

	static bool Prepare(IPlatformFile& Disk, const FLoadoutOutput& Output, FChange& Change, TArray<FIssue>& Issues)
	{
		Change.Target = Output.Path;
		Change.Stage = Output.Path + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
		Change.Backup = Change.Stage + TEXT(".bak");
		if (Output.Status == ELoadoutStatus::Update)
		{
			if (Disk.IsReadOnly(*Output.Path) || Disk.IsSymlink(*Output.Path) == ESymlinkResult::Symlink ||
				!FFileHelper::LoadFileToArray(Change.Before, *Output.Path))
			{
				return Refuse(Issues, Output.Path, TEXT("Cannot replace a read-only, linked or unreadable output."));
			}
			if (Change.Before.Num() >= 3 && Change.Before[0] == 0xef && Change.Before[1] == 0xbb && Change.Before[2] == 0xbf)
			{
				Change.After.Append({0xef, 0xbb, 0xbf});
			}
			else if (Change.Before.Num() < 2 || Change.Before[0] != '/' || Change.Before[1] != '/')
			{
				return Refuse(Issues, Output.Path, TEXT("Expected a generated UTF-8 source."));
			}
		}
		else if (Output.Status != ELoadoutStatus::New || !Unoccupied(Disk, Output.Path))
		{
			return Refuse(Issues, Output.Path, TEXT("Output path already occupied."));
		}
		const FTCHARToUTF8 Bytes(*Output.Source, Output.Source.Len());
		Change.After.Append(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length());
		if (!FFileHelper::SaveArrayToFile(Change.After, *Change.Stage, &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
		{
			return Refuse(Issues, Output.Path, TEXT("Cannot write staging file ") + Change.Stage);
		}
		Change.bStaged = true;
		return true;
	}

	// All previews (including an editor's in-memory plan) are untrusted here. Derive paths
	// and bytes again from the disk manifest and compare before making anything visible.
	static bool Install(const FLoadoutPlan& Plan, TArray<FIssue>& Issues, TFunctionRef<bool(int32)> BeforeMove)
	{
		IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
		FLoadoutPlan Verified;
		if (!PlanLoadouts(Plan.Manifest, Verified, Issues)) { return false; }
		if (!Matches(Plan, Verified, false)) { return Refuse(Issues, Plan.Manifest, TEXT("Stale loadout preview. Refresh before saving.")); }

		TArray<FChange> Changes;
		bool bCommitted = false;
		ON_SCOPE_EXIT { Finish(Disk, Changes, bCommitted, Issues); };
		for (const auto& Output : Verified.Outputs)
		{
			if (Output.Status == ELoadoutStatus::Current) { continue; }
			if (!Prepare(Disk, Output, Changes.AddDefaulted_GetRef(), Issues)) { return false; }
		}
		if (Changes.IsEmpty()) { return true; }
		FLoadoutPlan Check;
		if (!PlanLoadouts(Plan.Manifest, Check, Issues) || !Matches(Verified, Check, false))
		{
			return Refuse(Issues, Plan.Manifest, TEXT("Sources changed while staging the loadouts."));
		}
		for (int32 I = 0; I < Changes.Num(); ++I)
		{
			FChange& Change = Changes[I];
			if (!Change.Before.IsEmpty())
			{
				if (!Unoccupied(Disk, Change.Backup) || !Disk.MoveFile(*Change.Backup, *Change.Target))
				{
					return Refuse(Issues, Change.Target, TEXT("Cannot reserve the original output."));
				}
				Change.bBackedUp = true;
				if (!SameBytes(Change.Backup, Change.Before))
				{
					return Refuse(Issues, Change.Target, TEXT("Output changed before installation."));
				}
			}
			if (!BeforeMove(I) || !Unoccupied(Disk, Change.Target) || !SameBytes(Change.Stage, Change.After) ||
				!Disk.MoveFile(*Change.Target, *Change.Stage))
			{
				return Refuse(Issues, Change.Target, TEXT("Cannot install generated output."));
			}
			Change.bStaged = false;
			Change.bInstalled = true;
		}
		if (!PlanLoadouts(Plan.Manifest, Check, Issues) || !Matches(Verified, Check, true))
		{
			return Refuse(Issues, Plan.Manifest, TEXT("Installed skill sets could not be verified."));
		}
		bCommitted = true;
		return true;
	}
}

namespace UE::DreamSkill::Compiler
{
	bool WriteLoadouts(const FLoadoutPlan& Plan, TArray<FIssue>& Issues)
	{
		return Loadouts::Install(Plan, Issues, [](int32) { return true; }) && Issues.IsEmpty();
	}
}
