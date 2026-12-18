// Copyright DreamMoon. All Rights Reserved.

#include "DskWorkspace.h"
#include "SDskReplay.h"
#include "SDskWorkspace.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/Docking/SDockTab.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Tests
{
	struct FSources
	{
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp")
			/ (TEXT("DreamSkillWorkspace_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		const FString Root = Folder / TEXT("Rin.dsks");
		const FString Skill = Folder / TEXT("Slash.dsk");
		const FString Library = Folder / TEXT("Shared.dskl");
		const FString Tree = Folder / TEXT("Combat.dtr");
		bool bOwned = false;
		FWorkspace Document;

		static bool Write(const FString& File, const FString& Value)
		{
			return FFileHelper::SaveStringToFile(Value, *File, FFileHelper::EEncodingOptions::ForceUTF8);
		}

		bool Open(FAutomationTestBase& Test)
		{
			bOwned = !FPaths::DirectoryExists(Folder) && IFileManager::Get().MakeDirectory(*Folder, true);
			const bool bCreated = bOwned && Write(Root, TEXT(R"DSK(use "Shared.dskl" as C
SkillSet Rin {
    Character = BP_Rin
    Tree = "Combat.dtr"
    FrameRate = 60
    InputBuffer = C.Buffer
    Backend = GAS
    Skills { Sword = Slash }
    Inputs { IA_Light = Input.Light }
    Animation { Channels { Body = Slot(FullBody, Group = Main) } }
})DSK"))
				&& Write(Library, TEXT("Library Shared {\r\n    Const Time Buffer = 180ms\n}"))
				&& Write(Tree, TEXT("StateTree(Name=\"ST_Rin\", Schema=SkillComponent) {\n    SkillRoutes {\n        Light from Idle -> Sword.A1 on Input.Light\n    }\n}"))
				&& Write(Skill, TEXT("Skill Slash {\r\n    Entry = A1\r\n    Ability = GA_Test\r\n    Action A1 {\r\n")
					TEXT("        Duration = 1s\r\n        Markers { Open = 400ms }\r\n        Timeline {\r\n")
					TEXT("            combo\r\n                @Open..60% window Chain // keep\r\n        }\r\n")
					TEXT("        Transitions { Finish -> End on Completed }\r\n    }\r\n}"));
			FString Error;
			if (!Test.TestTrue(TEXT("Create source closure"), bCreated && Document.Open(Root, Error))) { return false; }
			for (const auto& Issue : Document.Diagnostics()) { Test.AddError(Issue.Diagnostic.Code + TEXT(" ") + Issue.Diagnostic.Message); }
			return Test.TestTrue(TEXT("Open compiled source set"), Document.Valid() && Document.Files().Num() == 4);
		}

		~FSources()
		{
			if (!bOwned) { return; }
			auto& Disk = IFileManager::Get();
			for (const auto& File : { Root, Skill, Library, Tree }) { Disk.Delete(*File); }
			Disk.DeleteDirectory(*Folder, false, false);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDraft, "DreamSkill.Editor.Workspace.Drafts",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDraft::RunTest(const FString& Parameters)
	{
		FSources Files;
		if (!Files.Open(*this)) { return false; }
		auto& Doc = Files.Document;
		const FString Id = Doc.Set().Fingerprint;
		TestTrue(TEXT("Edit shared library"), Doc.Select(TEXT("Shared.dskl")));
		Doc.Edit(TEXT("Library Shared {\n    Const Time Buffer = 210ms\n}"));
		TestTrue(TEXT("Mixed endings remain intact"), Doc.Text().Equals(TEXT("Library Shared {\r\n    Const Time Buffer = 210ms\n}"), ESearchCase::CaseSensitive));
		TestTrue(TEXT("Live drafts compile"), Doc.Valid() && Doc.Set().InputBufferMs == 210 && Doc.Set().Fingerprint != Id);
		Doc.Select(TEXT("Combat.dtr"));
		Doc.Edit(Doc.Text().Replace(TEXT("Sword.A1"), TEXT("Sword.Unknown")));
		TestTrue(TEXT("Bad dependency diagnosed"), !Doc.Valid() && Doc.Diagnostics().Num() && Doc.Diagnostics()[0].File == TEXT("Combat.dtr"));
		TestTrue(TEXT("Undo across files"), Doc.Undo() && Doc.Valid() && Doc.Undo() && Doc.Set().Fingerprint == Id && !Doc.Dirty());
		TestTrue(TEXT("Redo library"), Doc.Undo(true) && Doc.Current() == TEXT("Shared.dskl") && Doc.Dirty());
		FString Error, Actual;
		const FString External = TEXT("Library Shared {\r\n    Const Time buffer = 180ms\n}");
		TestTrue(TEXT("External edit"), FSources::Write(Files.Library, External));
		TestTrue(TEXT("Refuse even case-only overwrite"), !Doc.Save(Error) && !Error.IsEmpty() && Doc.Dirty()
			&& FFileHelper::LoadFileToString(Actual, *Files.Library) && Actual.Equals(External, ESearchCase::CaseSensitive));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClipEdit, "DreamSkill.Editor.Workspace.ClipRoundTrip",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FClipEdit::RunTest(const FString& Parameters)
	{
		FSources Files;
		if (!Files.Open(*this)) { return false; }
		auto& Doc = Files.Document;
		const auto* Action = Doc.FindAction(TEXT("Sword.A1"));
		if (!TestTrue(TEXT("Window clip"), Action && Action->Clips.Num() == 1)) { return false; }
		const FGuid Id = Action->Clips[0].StableId;
		FString Error;
		const bool bMoved = Doc.MoveClip(Id, 420, 640, Error);
		if (!TestTrue(TEXT("Move range: ") + Error, bMoved)) { return false; }
		TestTrue(TEXT("Preserve marker, percent, comment and CRLF"), Doc.Text().Contains(TEXT("@Open+20ms..64% window Chain // keep\r\n")));
		TestTrue(TEXT("Invalid range is inert"), !Doc.MoveClip(Id, 650, 640, Error) && Doc.Valid());
		TestTrue(TEXT("One undo for the entire gesture"), Doc.Undo() && !Doc.Dirty() && Doc.Undo(true) && Doc.Dirty());
		if (!TestTrue(TEXT("Save active file"), Doc.Save(Error) && !Doc.Dirty())) { return false; }
		TArray<uint8> Bytes;
		TestTrue(TEXT("Preserve BOM"), FFileHelper::LoadFileToArray(Bytes, *Files.Skill) && Bytes.Num() > 3
			&& Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf);
		FWorkspace Reload;
		TestTrue(TEXT("Same IR after reload"), Reload.Open(Files.Root, Error) && Reload.Valid() && Reload.Set().Fingerprint == Doc.Set().Fingerprint);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorkspaceInput, "DreamSkill.Editor.Workspace.InputTrace",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FWorkspaceInput::RunTest(const FString& Parameters)
	{
		FSources Files;
		if (!Files.Open(*this)) { return false; }
		TArray<FDreamSkillSimFrame> Rows;
		FString Error;
		const FString Source = TEXT("0 IA_Light Stamina=20\n400\n600\n1000");
		const bool bRan = RunInputs(Files.Document, Source, Rows, Error);
		if (!TestTrue(TEXT("Play transient skill set: ") + Error, bRan && Rows.Num() == 4)) { return false; }
		TestTrue(TEXT("Selected edge traces to the route"), Rows[0].State == TEXT("Sword.A1") && Rows[0].SourceFile == TEXT("Combat.dtr")
			&& Rows[0].SourceLine == 3 && Rows[0].CommandId && Rows[0].bConsumed);
		TestTrue(TEXT("Linked time and windows"), Rows[1].LocalMs == 400 && Rows[1].OpenWindows.Contains(TEXT("Chain")) && Rows[2].OpenWindows.IsEmpty());
		TestTrue(TEXT("Return to idle"), Rows.Last().State == TEXT("Idle"));
		TestTrue(TEXT("No stale results on error"), !RunInputs(Files.Document, TEXT("now IA_Light"), Rows, Error) && Rows.IsEmpty() && !Error.IsEmpty());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorkspaceTab, "DreamSkill.Editor.Workspace.ToolsTab",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FWorkspaceTab::RunTest(const FString& Parameters)
	{
		FSources Files;
		if (!Files.Open(*this)) { return false; }
		const auto Tabs = FGlobalTabmanager::Get();
		const FTabId TabId(TEXT("DreamSkillWorkspace"));
		const bool bExisting = Tabs->FindExistingLiveTab(TabId).IsValid();
		const auto Tab = Tabs->TryInvokeTab(TabId);
		if (!TestTrue(TEXT("Open Tools workspace"), Tab.IsValid())) { return false; }
		auto Panel = SNew(SDskWorkspace);
		TestTrue(TEXT("Populate an independent panel without touching the user's session"), Panel->Open(Files.Root));
		if (!bExisting) { Tab->RequestCloseTab(); }
		return !HasAnyErrors();
	}
}
#endif
