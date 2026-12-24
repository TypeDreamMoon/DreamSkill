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
				if (!bDone)
				{
					const FString Reason = TEXT("Original retained at ") + Change.Backup;
					if (bSuccess) { Issues.Add(FIssue{Change.Target, {TEXT("DSK8111"), Reason, {}}}); }
					else { Refuse(Issues, Change.Target, Reason); }
				}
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

	// Never delete a retired set: references in other content roots may still need it.
	// Inspect only the signature line of siblings regardless of the size of the set.
	static void ReportRetired(const FLoadoutPlan& Plan, TArray<FIssue>& Issues)
	{
		const FString Folder = FPaths::GetPath(Plan.Manifest);
		const FString Prefix = TEXT("// DreamSkill.Loadout/1 ") + FPaths::GetCleanFilename(Plan.Manifest) + TEXT(" ");
		const FTCHARToUTF8 Encoded(*Prefix);
		TSet<FString> Active;
		for (const auto& Item : Plan.Outputs) { Active.Add(FPaths::GetCleanFilename(Item.Path)); }
		TArray<FString> Candidates;
		IFileManager::Get().FindFiles(Candidates, *(Folder / TEXT("*.dsks")), true, false);
		Candidates.Sort();
		auto& Disk = FPlatformFileManager::Get().GetPlatformFile();
		for (const FString& Name : Candidates)
		{
			if (Active.Contains(Name)) { continue; }
			const FString Path = Folder / Name;
			if (Disk.IsSymlink(*Path) == ESymlinkResult::Symlink) { continue; }
			TUniquePtr<IFileHandle> File(Disk.OpenRead(*Path));
			if (!File || File->Size() < Encoded.Length() + 41) { continue; }
			TArray<uint8> Bytes;
			Bytes.SetNumUninitialized(int32(FMath::Min<int64>(File->Size(), Encoded.Length() + 44)));
			if (!File->Read(Bytes.GetData(), Bytes.Num())) { continue; }
			const int32 Start = Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf ? 3 : 0;
			const int32 End = Start + Encoded.Length() + 40;
			if (Bytes.IsValidIndex(End) && (Bytes[End] == '\r' || Bytes[End] == '\n') &&
				FMemory::Memcmp(Bytes.GetData() + Start, Encoded.Get(), Encoded.Length()) == 0)
			{
				Issues.Add(FIssue{ Path, {TEXT("DSK8112"), TEXT("No longer declared by this manifest. Review references before retiring the retained set."), {}} });
			}
		}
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
		if (!Loadouts::Install(Plan, Issues, [](int32) { return true; })) { return false; }
		Loadouts::ReportRetired(Plan, Issues);
		return true;
	}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace UE::DreamSkill::Compiler::LoadoutTests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskLoadoutTransactions, "DreamSkill.Compiler.Loadouts.Transactions",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskLoadoutTransactions::RunTest(const FString&)
	{
		auto& Disk = FPlatformFileManager::Get().GetPlatformFile();
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp") /
			(TEXT("LoadoutTest_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		if (Disk.DirectoryExists(*Folder) || !Disk.CreateDirectoryTree(*Folder)) { return false; }
		const FString Manifest = Folder / TEXT("Workshop.loadouts.json");
		const FString Base = Folder / TEXT("Shared.dsks");
		const FString Skill = Folder / TEXT("Step.dsk");
		const FString First = Folder / TEXT("Day.dsks");
		const FString Second = Folder / TEXT("Night.dsks");
		ON_SCOPE_EXIT
		{
			for (const FString& Owned : { Manifest, Base, Skill, First, Second })
			{
				if (Disk.FileExists(*Owned)) { Disk.DeleteFile(*Owned); }
			}
			TestTrue(TEXT("No temporary files or backups left behind"), Disk.DeleteDirectory(*Folder));
		};
		auto Save = [](const FString& Path, const FString& Text)
		{
			return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		};
		auto Load = [](const FString& Path)
		{
			FString Text;
			FFileHelper::LoadFileToString(Text, *Path);
			return Text;
		};
		const FString Initial = TEXT(R"DSK({
			"Version":1, "Characters":{"Player":{"Base":"Shared"}}, "Weapons":{},
			"Loadouts":{"Day":{"Character":"Player","Weapons":[]},"Night":{"Character":"Player","Weapons":[]}}
		})DSK");
		const FString Next = Initial.Replace(TEXT("\"Base\":\"Shared\""), TEXT("\"Base\":\"Shared\",\"Skills\":{\"Back\":\"Step\"}"));
		const FString Action = TEXT("Skill Step {\n Entry = Cast\n Ability = GA_DreamSkill\n Action Cast { Duration = 100ms }\n}");
		if (!Save(Manifest, Initial) || !Save(Base, TEXT("SkillSet Shared { Skills { Move = Step } }")) || !Save(Skill, Action))
		{
			AddError(TEXT("Cannot prepare isolated loadout fixture."));
			return false;
		}
		TArray<FIssue> Issues;
		FLoadoutPlan Plan;
		if (!TestTrue(TEXT("Preview first install"), PlanLoadouts(Manifest, Plan, Issues))) { return false; }
		const auto StopAtSecond = [](int32 Index) { return Index != 1; };
		TestTrue(TEXT("Roll back a newly created file when the second move fails"),
			!Loadouts::Install(Plan, Issues, StopAtSecond) && !Disk.FileExists(*First) && !Disk.FileExists(*Second));
		if (!TestTrue(TEXT("Install complete pair"), WriteLoadouts(Plan, Issues))) { return false; }
		const auto Timestamp = Disk.GetTimeStamp(*First);
		TestTrue(TEXT("Unchanged batch does not touch files"), PlanLoadouts(Manifest, Plan, Issues)
			&& Plan.Outputs.Num() == 2 && Plan.Outputs[0].Status == ELoadoutStatus::Current &&
			WriteLoadouts(Plan, Issues) && Disk.GetTimeStamp(*First) == Timestamp);

		const FString OldFirst = Load(First).Replace(TEXT("\n"), TEXT("\r\n"));
		const FString OldSecond = Load(Second);
		if (!Save(First, OldFirst) || !Save(Manifest, Next) || !PlanLoadouts(Manifest, Plan, Issues)) { return false; }
		TestTrue(TEXT("Both outputs need replacement"), Plan.Outputs[0].Status == ELoadoutStatus::Update &&
			Plan.Outputs[1].Status == ELoadoutStatus::Update);
		TestTrue(TEXT("Roll back both original files after partial replacement"),
			!Loadouts::Install(Plan, Issues, StopAtSecond) && Load(First).Equals(OldFirst) && Load(Second).Equals(OldSecond));
		TestTrue(TEXT("A stale dependency invalidates the preview"), Save(Skill, Action + TEXT("\n// new"))
			&& !WriteLoadouts(Plan, Issues) && Load(First).Equals(OldFirst));
		TestTrue(TEXT("An edited second target blocks the whole batch"), Save(Skill, Action) && Save(Second, OldSecond + TEXT("// mine"))
			&& !WriteLoadouts(Plan, Issues) && Load(First).Equals(OldFirst) && Load(Second).EndsWith(TEXT("// mine")));
		TestTrue(TEXT("Replacing a valid owner preserves CRLF and LF per file"), Save(Second, OldSecond) &&
			WriteLoadouts(Plan, Issues) && Load(First).Contains(TEXT("\r\n")) && !Load(Second).Contains(TEXT("\r")) &&
			Load(Second).Contains(TEXT("Back = Step")));
		TestTrue(TEXT("Staged plan is not reusable after changing outputs"), !WriteLoadouts(Plan, Issues));
		const FString Retired = Load(Second);
		const FString Reduced = Next.Replace(TEXT(",\"Night\":{\"Character\":\"Player\",\"Weapons\":[]}"), TEXT(""));
		TestTrue(TEXT("Retiring a set retains the source with a warning"),
			Save(Manifest, Reduced) && PlanLoadouts(Manifest, Plan, Issues) && WriteLoadouts(Plan, Issues) &&
			Issues.Num() == 1 && Issues[0].Diagnostic.Code == TEXT("DSK8112") && Load(Second).Equals(Retired));
		return !HasAnyErrors();
	}
}
#endif
