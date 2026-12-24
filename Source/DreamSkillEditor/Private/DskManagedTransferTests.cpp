// Copyright DreamMoon. All Rights Reserved.

#include "DskSkillTransfer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskProductionAudit.h"
#include "DskWorkspace.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FManagedTransfer, "DreamSkill.Editor.Production.ManagedTransfer",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FManagedTransfer::RunTest(const FString&)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (!Plugin) { return false; }
		Compiler::FSourceCollection Example;
		if (!Example.Scan(Plugin->GetBaseDir() / TEXT("Examples/Production")) ||
			!Example.Files.Contains(TEXT("ScoutQuick.dsks")) || !Example.Files.Contains(TEXT("ScoutLong.dsks")) ||
			!Example.Files.Contains(TEXT("Scout.cases.json")) || !Example.Files.Contains(TEXT("Scout.loadouts.json")))
		{
			AddError(TEXT("Missing the production loadout fixture."));
			return false;
		}
		const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp")
			/ (TEXT("Transfer-") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		const FString Folder = Root / TEXT("Source");
		const FString Target = Root / TEXT("ScoutQuick");
		auto& Disk = IFileManager::Get();
		if (Disk.DirectoryExists(*Root) || !Disk.MakeDirectory(*Folder, true)) { return false; }
		TArray<FString> Names = Example.OrderedFiles();
		Names.Append({TEXT("Other.dsks"), TEXT("Other.cases.json"), TEXT("Second.loadouts.json"), TEXT("ScoutLong.dskbindings.json")});
		ON_SCOPE_EXIT
		{
			for (const FString& Dir : {Folder, Target})
			{
				for (const auto& Name : Names) { Disk.Delete(*(Dir / Name), false); }
				Disk.DeleteDirectory(*Dir);
			}
			Disk.DeleteDirectory(*Root);
		};
		auto Write = [&](const FString& File, const FString& Text)
		{
			return FFileHelper::SaveStringToFile(Text, *(Folder / File), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		};
		for (const auto& Pair : Example.Files)
		{
			if (Pair.Key != TEXT("ScoutLong.dsks") && !Write(Pair.Key, Pair.Value)) { return false; }
		}
		FWorkspace Doc;
		FString Error, Result;
		if (!Doc.Open(Folder / TEXT("ScoutQuick.dsks"), Error) || !Doc.Valid()) { AddError(Error); return false; }
		auto Reject = [&](const TCHAR* Reason)
		{
			TestTrue(Reason, !Transfer::Export(Doc, Root, Result, Error) && Result.IsEmpty() &&
				!Error.IsEmpty() && !Disk.DirectoryExists(*Target));
		};
		Reject(TEXT("A missing sibling must be generated first"));
		const FString& Long = Example.Files.FindChecked(TEXT("ScoutLong.dsks"));
		if (!Write(TEXT("ScoutLong.dsks"), Long + TEXT("\n// Changed\n"))) { return false; }
		Reject(TEXT("Do not migrate a manually modified sibling"));
		if (!Write(TEXT("ScoutLong.dsks"), Long) ||
			!Write(TEXT("Second.loadouts.json"), Example.Files.FindChecked(TEXT("Scout.loadouts.json")))) { return false; }
		Reject(TEXT("Reject multiple owners"));
		const FString& Suite = Example.Files.FindChecked(TEXT("Scout.cases.json"));
		if (!Write(TEXT("Second.loadouts.json"), TEXT(R"({"Version":1,"Loadouts":{"Other":{}}})")) ||
			!Write(TEXT("Other.dsks"), TEXT("unrelated draft")) ||
			!Write(TEXT("Other.cases.json"), Suite.Replace(TEXT("ScoutLong"), TEXT("Other")))) { return false; }
		Reject(TEXT("Mixed replay suites must be split by the author"));
		if (!Write(TEXT("Other.cases.json"), Suite.Replace(TEXT("ScoutQuick"), TEXT("Other")).Replace(TEXT("ScoutLong"), TEXT("Another"))) ||
			!Write(TEXT("ScoutLong.dskbindings.json"), TEXT(R"({"Version":1,"State":"Primary.Jab","Assets":{"Sample":"/Game/Unit.Unit"}})")))
		{
			return false;
		}
		if (!Doc.Select(TEXT("Thrust.dsk"))) { return false; }
		const FString Modified = Doc.Text().Replace(TEXT("Power = 12"), TEXT("Power = 18"));
		Doc.Edit(Modified);
		if (!TestTrue(TEXT("Unsaved attack change is valid"), Doc.Dirty() && Doc.Valid())) { return false; }
		if (!Transfer::Export(Doc, Root, Result, Error)) { AddError(Error); return false; }

		Compiler::FSourceCollection Copy;
		Compiler::FProductionAudit Audit;
		if (!Copy.Scan(Target)) { return false; }
		Audit.Run(Copy);
		TestTrue(TEXT("Every weapon, shared dependency and replay survives"), Audit.Passed() && Audit.PassedCases == 4 &&
			Example.OrderedFiles() == Copy.OrderedFiles() && Audit.Entries.Num() == 3 && Audit.Profiles.Num() == 3);
		TestTrue(TEXT("Sibling wizard preset preserved"), Disk.FileExists(*(Target / TEXT("ScoutLong.dskbindings.json"))));
		FWorkspace Opened;
		TestTrue(TEXT("Entry fingerprint and draft content round-trip without saving the source"),
			Opened.Open(Result, Error) && Opened.Valid() && Opened.Set().Fingerprint == Doc.Set().Fingerprint &&
			Copy.Files.FindRef(TEXT("Thrust.dsk")) == Modified && Doc.Dirty() && Doc.MatchesDisk(TEXT("Thrust.dsk")));
		TestFalse(TEXT("Never replace an existing transfer"), Transfer::Export(Doc, Root, Result, Error));
		return !HasAnyErrors();
	}
}
#endif
