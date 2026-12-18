// Copyright DreamMoon. All Rights Reserved.

#include "DskSkillWizard.h"
#include "SDskReplay.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Wizard::Tests
{
	struct FFixture
	{
		FOptions Options;
		FWorkspace Doc;
		FString Path, Error;
		FName State;
		bool bOwned = false;

		FFixture()
		{
			Options.ParentFolder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp")
				/ (TEXT("DreamSkillWizard_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
			Options.SetId = TEXT("Arena");
			Options.DisplayName = TEXT("直拳");
			bOwned = !FPaths::DirectoryExists(Options.ParentFolder) && IFileManager::Get().MakeDirectory(*Options.ParentFolder, true);
		}

		~FFixture()
		{
			if (!bOwned) { return; }
			IFileManager& Disk = IFileManager::Get();
			const FString Folder = Options.ParentFolder / TEXT("Arena");
			for (const auto* File : { TEXT("Arena.dsks"), TEXT("Arena.dtr"), TEXT("Strike.dsk"), TEXT("Kick.dsk"), TEXT("Slash.dsk") })
			{
				Disk.Delete(*(Folder / File));
			}
			Disk.DeleteDirectory(*Folder, false, false);
			Disk.DeleteDirectory(*Options.ParentFolder, false, false);
		}

		bool Start(FAutomationTestBase& Test)
		{
			if (!bOwned || !Create(Doc, false, Options, Path, State, Error) || !Doc.Open(Path, Error) || !Doc.Valid())
			{
				Test.AddError(TEXT("Create and reopen isolated set. ") + Error);
				return false;
			}
			return true;
		}

		bool Append() { return Create(Doc, true, Options, Path, State, Error); }
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWizardCreate, "DreamSkill.Editor.Workspace.Wizard.CreateAndReplay",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FWizardCreate::RunTest(const FString& Parameters)
	{
		FFixture Files;
		if (!Files.Start(*this)) { return false; }
		auto& Doc = Files.Doc;
		const auto* Skill = Doc.Set().Slots.Find(TEXT("Strike"));
		const auto* Action = Doc.FindAction(Files.State);
		if (!TestTrue(TEXT("Open the new action"), Files.State == TEXT("Strike.Cast") && Doc.Files().Num() == 3 && Action && Skill)) { return false; }
		TestTrue(TEXT("Compiled layered animation and hit"), Doc.Set().Channels.Num() == 3 && Action->Clips.Num() == 5 &&
			Skill->DisplayName.ToString() == TEXT("直拳") && Skill->Hits.Num() == 1 && Skill->Hits[0].Socket == TEXT("hand_r") &&
			Action->HitEvents.Num() == 1 && Action->HitEvents[0].StartMs == 200 && Action->HitEvents[0].EndMs == 300);
		TArray<FDreamSkillSimFrame> Frames;
		TestTrue(TEXT("Physical input, cancel window, automatic finish"),
			RunInputs(Doc, TEXT("0 IA_Strike\n400\n600"), Frames, Files.Error) && Frames.Num() == 3 &&
			Frames[0].State == Files.State && Frames[0].bConsumed && Frames[1].OpenWindows.Contains(TEXT("Evade")) && Frames[2].State == TEXT("Idle"));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWizardAppend, "DreamSkill.Editor.Workspace.Wizard.AppendAndPreserve",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FWizardAppend::RunTest(const FString& Parameters)
	{
		FFixture Files;
		Files.Options.bLayered = false;
		if (!Files.Start(*this)) { return false; }
		auto& Doc = Files.Doc;
		for (const auto* File : { TEXT("Arena.dsks"), TEXT("Arena.dtr") })
		{
			const FString Source = TEXT("// 注释 } Skills { }\r\n") + Doc.Draft(File).Replace(TEXT("\n"), TEXT("\r\n"))
				.Replace(TEXT("Slot(FullBody,"), TEXT("Slot(FullBody, Exclusive = true,")) + TEXT("// }");
			if (!TestTrue(TEXT("Write UTF-8 BOM"), FFileHelper::SaveStringToFile(Source, *(Doc.Root() / File), FFileHelper::EEncodingOptions::ForceUTF8))) { return false; }
		}
		if (!TestTrue(TEXT("Reopen decorated files"), Doc.Open(Files.Path, Files.Error) && Doc.Valid())) { return false; }
		Files.Options.SkillId = TEXT("Kick");
		Files.Options.DurationMs = 900;
		Files.Options.RadiusCm = 40;
		Files.Options.bLayered = true;
		TestTrue(TEXT("Runtime plan rejects overlapping exclusive body before writing"), !Files.Append() &&
			Files.Error.Contains(TEXT("关闭双臂分层")) && Doc.MatchesDisk(TEXT("Arena.dsks")) && !FPaths::FileExists(Doc.Root() / TEXT("Kick.dsk")));
		Files.Options.bLayered = false;
		if (!Files.Append()) { AddError(Files.Error); return false; }
		TestTrue(TEXT("Existing skill untouched"), Doc.MatchesDisk(TEXT("Strike.dsk")));
		if (!TestTrue(TEXT("Reopen both skills"), Doc.Open(Files.Path, Files.Error) && Doc.Valid() && Doc.Set().Slots.Num() == 2)) { return false; }
		for (const auto* File : { TEXT("Arena.dsks"), TEXT("Arena.dtr") })
		{
			TArray<uint8> Bytes;
			const FString Source = Doc.Draft(File);
			TestTrue(TEXT("Preserve comments, line endings and BOM"), Source.StartsWith(TEXT("// 注释 } Skills { }\r\n")) && Source.EndsWith(TEXT("// }"))
				&& !Source.Replace(TEXT("\r\n"), TEXT("")).Contains(TEXT("\n")) && FFileHelper::LoadFileToArray(Bytes, *(Doc.Root() / File))
				&& Bytes.Num() > 3 && Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf);
		}
		const auto* Action = Doc.FindAction(Files.State);
		const auto* Skill = Doc.Set().Slots.Find(TEXT("Kick"));
		TestTrue(TEXT("Single layer and configured timing"), Action && Action->DurationMs == 900 && Action->Clips.Num() == 3 &&
			Skill && Skill->Hits.Num() == 1 && Skill->Hits[0].RadiusCm == 40.f);
		TArray<FDreamSkillSimFrame> Frames;
		TestTrue(TEXT("Old and new routes are playable"), RunInputs(Doc, TEXT("0 IA_Strike\n600\n700 IA_Kick\n1600"), Frames, Files.Error)
			&& Frames.Num() == 4 && Frames[0].State == TEXT("Strike.Cast") && Frames[2].State == TEXT("Kick.Cast") && Frames[3].State == TEXT("Idle"));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWizardProtect, "DreamSkill.Editor.Workspace.Wizard.ProtectSources",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FWizardProtect::RunTest(const FString& Parameters)
	{
		FFixture Files;
		if (!Files.Start(*this)) { return false; }
		auto& Doc = Files.Doc;
		const FString Kick = Doc.Root() / TEXT("Kick.dsk");
		for (const auto* Invalid : { TEXT("strike"), TEXT("Arena"), TEXT("../Kick"), TEXT("CON"), TEXT("X\n}") })
		{
			Files.Options.SkillId = Invalid;
			TestTrue(TEXT("Reject unsafe or duplicate identifier"), !Files.Append() && !Files.Error.IsEmpty());
		}
		Files.Options.SkillId = TEXT("Kick");
		Doc.Edit(Doc.Text() + TEXT("\n// draft"));
		TestTrue(TEXT("Preserve dirty draft"), !Files.Append() && Doc.Dirty() && Doc.Undo() && !Doc.Dirty());
		TestTrue(TEXT("Detect external dependency edit"), FFileHelper::SaveStringToFile(Doc.Draft(TEXT("Strike.dsk")) + TEXT("// changed"),
			*(Doc.Root() / TEXT("Strike.dsk")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) && !Files.Append() && !FPaths::FileExists(Kick));
		if (!TestTrue(TEXT("Reopen after change"), Doc.Open(Files.Path, Files.Error) && Doc.Valid())) { return false; }
		FString Actual;
		TestTrue(TEXT("Never overwrite an unrelated source"), FFileHelper::SaveStringToFile(TEXT("unrelated"), *Kick)
			&& !Files.Append() && FFileHelper::LoadFileToString(Actual, *Kick) && Actual == TEXT("unrelated"));
		TestTrue(TEXT("No partial updates"), Doc.MatchesDisk(TEXT("Arena.dsks")) && Doc.MatchesDisk(TEXT("Arena.dtr")));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWizardAttach, "DreamSkill.Editor.Workspace.Wizard.AttachMissingTree",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FWizardAttach::RunTest(const FString& Parameters)
	{
		FFixture Files;
		auto& Doc = Files.Doc;
		const FString Folder = Files.Options.ParentFolder / TEXT("Arena");
		Files.Path = Folder / TEXT("Arena.dsks");
		if (!Files.bOwned || !IFileManager::Get().MakeDirectory(*Folder, true) ||
			!FFileHelper::SaveStringToFile(TEXT("SkillSet Arena {\n    Skills { Original = Strike } // keep\n}"), *Files.Path) ||
			!FFileHelper::SaveStringToFile(TEXT("Skill Strike {\n    Entry = Wait\n    Action Wait {\n        Duration = 1s\n")
				TEXT("        Transitions { Finish -> End on Completed }\n    }\n}"), *(Folder / TEXT("Strike.dsk"))) ||
			!Doc.Open(Files.Path, Files.Error) || !Doc.Valid())
		{
			AddError(TEXT("Open a minimal set without tree, channels or inputs."));
			return false;
		}
		Files.Options.SkillId = TEXT("Kick");
		if (!Files.Append()) { AddError(Files.Error); return false; }
		if (!TestTrue(TEXT("Reopen the expanded set"), Doc.Open(Files.Path, Files.Error) && Doc.Valid())) { return false; }
		TestTrue(TEXT("Keep compact slot and comment"), Doc.FindAction(TEXT("Original.Wait")) && Doc.Text().Contains(TEXT("} // keep")));
		TestTrue(TEXT("Add all missing declarations"), Doc.Set().Channels.Num() == 3 && Doc.Set().Inputs.Contains(TEXT("IA_Kick")) &&
			Doc.Set().Dependencies.Contains(TEXT("Arena.dtr")) && Doc.FindAction(TEXT("Kick.Cast")));
		const FString Tree = Folder / TEXT("Arena.dtr");
		const FString Conflicting = Doc.Draft(TEXT("Arena.dtr")).Replace(TEXT("Start_Kick"), TEXT("Start_Slash"));
		if (!TestTrue(TEXT("Create route ID conflict"), FFileHelper::SaveStringToFile(Conflicting, *Tree) &&
			Doc.Open(Files.Path, Files.Error) && Doc.Valid())) { return false; }
		Files.Options.SkillId = TEXT("Slash");
		TestTrue(TEXT("Preflight rejects the duplicate route before writing"), !Files.Append() && Files.Error.Contains(TEXT("DSK1101")) &&
			Doc.MatchesDisk(TEXT("Arena.dsks")) && Doc.MatchesDisk(TEXT("Arena.dtr")) && !FPaths::FileExists(Folder / TEXT("Slash.dsk")));
		return !HasAnyErrors();
	}
}
#endif
