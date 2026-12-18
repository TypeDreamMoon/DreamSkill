// Copyright DreamMoon. All Rights Reserved.

#include "DskWorkspace.h"
#include "DskGraphEdit.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Tests::SaveAll
{
	struct FFixture
	{
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp")
			/ (TEXT("DreamSkillSaveAll_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		const FString Entry = TEXT("Arena.dsks"), Skill = TEXT("Strike.dsk"), Tree = TEXT("Routes.dtr");
		FWorkspace Doc;
		FString Error;
		bool bOwned = false;

		bool Prepare(FAutomationTestBase& Test)
		{
			using EEncoding = FFileHelper::EEncodingOptions;
			bOwned = !FPaths::DirectoryExists(Folder) && IFileManager::Get().MakeDirectory(*Folder, true);
			if (!bOwned || !FFileHelper::SaveStringToFile(TEXT("SkillSet Arena {\n    Tree = \"Routes.dtr\"\n")
				TEXT("    Skills { Main = Strike }\n    Inputs { IA_Start = Input.Start }\n}\n"), *(Folder / Entry), EEncoding::ForceUTF8WithoutBOM)
				|| !FFileHelper::SaveStringToFile(TEXT("Skill Strike {\r\n    Entry = First\r\n    Action First {\r\n")
					TEXT("        Duration = 500ms\r\n        Transitions { Exit -> End on Completed }\r\n    }\r\n}\r\n"),
					*(Folder / Skill), EEncoding::ForceUTF8)
				|| !FFileHelper::SaveStringToFile(TEXT("StateTree(Name=\"ST_Arena\", Schema=SkillComponent) {\n    SkillRoutes {\n    }\n}\n"),
					*(Folder / Tree), EEncoding::ForceUTF8WithoutBOM) || !Doc.Open(Folder / Entry, Error) || !Doc.Valid())
			{
				Test.AddError(TEXT("Cannot create isolated set. ") + Error);
				return false;
			}
			GraphEdit::FEdge Edge;
			Edge.From = TEXT("Idle");
			Edge.Id = TEXT("Start");
			Edge.To = TEXT("Main.Next");
			Edge.Trigger = TEXT("Input.Start");
			if (!GraphEdit::AddAction(Doc, TEXT("Main"), TEXT("Next"), 300, Error) || !GraphEdit::WriteEdge(Doc, {}, Edge, Error))
			{
				Test.AddError(Error);
				return false;
			}
			return Test.TestTrue(TEXT("Two drafts and unchanged disk"), Doc.Dirty(Skill) && Doc.Dirty(Tree) && !Doc.Dirty(Entry) &&
				Doc.MatchesDisk(Skill) && Doc.MatchesDisk(Tree) && Doc.Select(Entry));
		}

		~FFixture()
		{
			if (!bOwned) { return; }
			auto& Disk = IFileManager::Get();
			for (const auto& File : { Entry, Skill, Tree }) { Disk.Delete(*(Folder / File), false, true); }
			Disk.DeleteDirectory(*Folder, false, false);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSaveGraph, "DreamSkill.Editor.Workspace.SaveAll.Graph",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSaveGraph::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Prepare(*this)) { return false; }
		auto& Doc = F.Doc;
		const FString Id = Doc.Set().Fingerprint;
		auto& Disk = FPlatformFileManager::Get().GetPlatformFile();
		const FString Entry = F.Folder / F.Entry;
		if (!TestTrue(TEXT("Lock the unchanged set"), Disk.SetReadOnly(*Entry, true))) { return false; }
		const bool bSaved = Doc.SaveAll(F.Error);
		if (!TestTrue(TEXT("Unlock the unchanged set"), Disk.SetReadOnly(*Entry, false))) { return false; }
		if (!bSaved) { AddError(F.Error); return false; }
		TestTrue(TEXT("Clean without selecting or rewriting the entry"), !Doc.Dirty() && Doc.Current() == F.Entry &&
			Doc.MatchesDisk(F.Entry) && Doc.MatchesDisk(F.Skill) && Doc.MatchesDisk(F.Tree));
		TArray<uint8> SkillBytes, TreeBytes;
		TestTrue(TEXT("Keep individual UTF-8 BOM and line endings"), FFileHelper::LoadFileToArray(SkillBytes, *(F.Folder / F.Skill))
			&& SkillBytes.Num() > 3 && SkillBytes[0] == 0xef && SkillBytes[1] == 0xbb && SkillBytes[2] == 0xbf
			&& FFileHelper::LoadFileToArray(TreeBytes, *(F.Folder / F.Tree)) && !TreeBytes.IsEmpty() && TreeBytes[0] == 'S'
			&& Doc.Draft(F.Skill).Contains(TEXT("Action Next {\r\n")));
		FWorkspace Reload;
		TestTrue(TEXT("Reload both documents as one graph"), Reload.Open(F.Folder / F.Entry, F.Error) &&
			Reload.Valid() && Reload.Set().Fingerprint == Id && Reload.FindAction(TEXT("Main.Next")));
		TestTrue(TEXT("Undo and redo remain relative to the saved drafts"), Doc.Undo() && Doc.Dirty(F.Tree) && !Doc.Dirty(F.Skill)
			&& Doc.Undo() && Doc.Dirty(F.Skill) && Doc.Undo(true) && Doc.Undo(true) && !Doc.Dirty());
		TestTrue(TEXT("Save an entry change too"), Doc.ApplyDraft(F.Entry, Doc.Draft(F.Entry) + TEXT("// changed\n"), F.Error) &&
			Doc.SaveAll(F.Error) && !Doc.Dirty() && Doc.MatchesDisk(F.Entry));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProtectGraph, "DreamSkill.Editor.Workspace.SaveAll.Protection",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FProtectGraph::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Prepare(*this)) { return false; }
		auto& Doc = F.Doc;
		auto Reject = [&]
		{
			return !Doc.SaveAll(F.Error) && !F.Error.IsEmpty() && Doc.Dirty(F.Skill) && Doc.Dirty(F.Tree)
				&& Doc.MatchesDisk(F.Skill) && Doc.MatchesDisk(F.Tree) && Doc.Current() == F.Entry;
		};
		Doc.Edit(TEXT("SkillSet Arena {"));
		TestTrue(TEXT("Invalid draft cannot partially save"), !Doc.Valid() && Reject() && Doc.Undo());
		IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
		const FString Path = F.Folder / F.Tree;
		if (!TestTrue(TEXT("Lock the isolated route source"), Disk.SetReadOnly(*Path, true))) { return false; }
		TestTrue(TEXT("Read-only source blocks the batch"), Reject());
		if (!TestTrue(TEXT("Unlock the fixture"), Disk.SetReadOnly(*Path, false))) { return false; }
		const FString External = Doc.Text() + TEXT("// external edit\n");
		FString Actual;
		TestTrue(TEXT("Even a clean dependency must match the snapshot"), FFileHelper::SaveStringToFile(External, *(F.Folder / F.Entry),
			FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) && Reject() && FFileHelper::LoadFileToString(Actual, *(F.Folder / F.Entry))
			&& Actual.Equals(External, ESearchCase::CaseSensitive));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRollbackGraph, "DreamSkill.Editor.Workspace.SaveAll.Rollback",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRollbackGraph::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Prepare(*this)) { return false; }
		auto& Doc = F.Doc;
		// A leading U+FEFF is valid source trivia. On disk the reader consumes it as a BOM,
		// forcing the post-install fingerprint check to fail after both replacements.
		const FString Draft = FString::Chr(TCHAR(0xfeff)) + Doc.Draft(F.Tree);
		if (!Doc.ApplyDraft(F.Tree, Draft, F.Error)) { AddError(F.Error); return false; }
		TestTrue(TEXT("Failed verification restores both originals and retains drafts"), !Doc.SaveAll(F.Error) &&
			F.Error.Contains(TEXT("写入后校验失败")) && Doc.MatchesDisk(F.Skill) && Doc.MatchesDisk(F.Tree) && Doc.Dirty(F.Skill) &&
			Doc.Dirty(F.Tree) && Doc.Current() == F.Tree && Doc.Text().Equals(Draft, ESearchCase::CaseSensitive));
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *(F.Folder / TEXT("*")), true, false);
		TestTrue(TEXT("No temporary files, recovery by undo"), Files.Num() == 3 && Doc.Undo() && Doc.SaveAll(F.Error) && !Doc.Dirty());
		return !HasAnyErrors();
	}
}
#endif
