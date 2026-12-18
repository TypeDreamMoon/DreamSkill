// Copyright DreamMoon. All Rights Reserved.

#include "DskWorkspace.h"
#include "DskSlate.h"
#include "DskSourceText.h"
#include "SDskTimeline.h"
#include "SDskSkillProperties.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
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

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAtomicDraft, "DreamSkill.Editor.Workspace.StructuredDraft",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FAtomicDraft::RunTest(const FString& Parameters)
	{
		FSources Files;
		if (!Files.Open(*this)) { return false; }
		auto& Doc = Files.Document;
		const FString Name(TEXT("Slash.dsk")), Saved = Doc.Draft(Name), Root = Doc.Current();
		FString Error;
		TestTrue(TEXT("Loaded source matches disk"), Doc.MatchesDisk(Name));
		TestFalse(TEXT("Invalid source rejected"), Doc.ApplyDraft(Name, TEXT("Skill Broken {"), Error));
		TestTrue(TEXT("No changes on failure"), Doc.Current() == Root && !Doc.Dirty() && !Doc.Undo() && Doc.Valid());
		TestTrue(TEXT("Update one action"), Doc.ApplyDraft(Name, Saved.Replace(TEXT("1s"), TEXT("1300ms")), Error));
		TestTrue(TEXT("Recompiled and selected"), Doc.Current() == Name && Doc.FindAction(TEXT("Sword.A1"))->DurationMs == 1300);
		TestTrue(TEXT("One undo"), Doc.Undo() && Doc.Text() == Saved && !Doc.Dirty());
		TestTrue(TEXT("Rejected edit keeps redo"), !Doc.ApplyDraft(Name, TEXT("bad"), Error) && Doc.Undo(true) && Doc.Dirty());
		TestTrue(TEXT("External file change detected"), FSources::Write(Files.Skill, Saved + TEXT("// outside")) && !Doc.MatchesDisk(Name));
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

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStudioWorkflow, "DreamSkill.Editor.Workspace.ActionInspector",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FStudioWorkflow::RunTest(const FString& Parameters)
	{
		FSources Files;
		if (!Files.Open(*this)) { return false; }
		auto Panel = SNew(SDskWorkspace);
		if (!TestTrue(TEXT("Open and select a playable entry"), Panel->Open(Files.Root) && Panel->Selected == TEXT("Sword.A1"))) { return false; }
		const auto* Action = Panel->Document->FindAction(Panel->Selected);
		if (!TestTrue(TEXT("Window ready"), Action && Action->Clips.Num() == 1)) { return false; }
		const FGuid Id = Action->Clips[0].StableId;
		Panel->Filter->SetText(INVTEXT("Sword.A1"));
		Panel->Pick(Id);
		TestTrue(TEXT("Pick keeps viewport and follows source"), Panel->PositionMs == 400 && Panel->Clip == Id &&
			Panel->ViewMode == SDskWorkspace::EView::Preview && Panel->Document->Current() == TEXT("Slash.dsk"));
		Panel->StepFrame(1);
		TestEqual(TEXT("One frame at 60 fps"), Panel->PositionMs, 417);
		Panel->EditTiming(Id, 420, 640);
		TestTrue(TEXT("Inspector follows the validated draft"), Panel->Document->Dirty() && Panel->PositionMs == 420 &&
			Panel->Clip == Id && Panel->Document->Text().Contains(TEXT("@Open+20ms..64%")));
		Panel->EditTiming(Id, 800, 200);
		TestTrue(TEXT("Invalid timing preserves previous edit"), Panel->PositionMs == 420 && Panel->Document->Valid());
		Panel->Pick(Id, true);
		TestTrue(TEXT("Reveal source without writing to disk"), Panel->ViewMode == SDskWorkspace::EView::Source && Panel->Caret == 9);
		Panel->Visit(TEXT("Sword.A1"));
		TestTrue(TEXT("Selecting action returns to pose preview"), Panel->ViewMode == SDskWorkspace::EView::Preview && !Panel->Clip.IsValid());
		TestTrue(TEXT("Undo both endpoints together"), Panel->Document->Undo() && !Panel->Document->Dirty());
		Panel->Refresh();
		Panel->Replay->LoadExample();
		Panel->Replay->RunExample();
		TestTrue(TEXT("Input round links the replay and timeline"), Panel->Side == SDskWorkspace::ESide::Replay && Panel->PositionMs == 100);
		Panel->Filter->SetText(FText::GetEmpty());
		Panel->InspectSkill(true);
		const auto Pending = Panel->Properties;
		if (!TestTrue(TEXT("Build property sheet"), Pending && Pending->Sheet.Groups().Num() > 0 &&
			Pending->Sheet.Groups()[0].Fields.Num() > 0)) { return false; }
		Pending->EditValue(Pending->Sheet.Groups()[0].Fields[0], INVTEXT("新动作名"));
		Panel->Select(TEXT("Idle"), 0);
		TestTrue(TEXT("Navigation preserves the origin and pending fields"), Panel->PendingProperties()
			&& Panel->Properties == Pending && Panel->PropertyState == TEXT("Sword.A1"));
		Panel->SaveAll();
		TestTrue(TEXT("Pending form cannot be silently saved"), !Panel->Document->Dirty() && Pending->HasPending());
		Pending->Apply();
		TestTrue(TEXT("Apply returns to the correct action and creates one draft"), Panel->Selected == TEXT("Sword.A1")
			&& Panel->Document->Dirty(TEXT("Slash.dsk")) && Panel->Document->Text().Contains(TEXT("新动作名"))
			&& !Panel->PendingProperties() && Panel->Properties != Pending);
		TestTrue(TEXT("Property edit is undoable"), Panel->Document->Undo() && !Panel->Document->Dirty());
		Panel->Refresh();
		Panel->Reveal(TEXT("Slash.dsk"), 9);
		Panel->Source->SetText(INVTEXT("Skill Slash {"));
		TestTrue(TEXT("Invalid source suspends the timeline"), !Panel->Document->Valid() && Panel->PositionMs == 0);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSourceColors, "DreamSkill.Editor.Workspace.ThemeAndSource",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSourceColors::RunTest(const FString& Parameters)
	{
		TestTrue(TEXT("Track colors retain theme keys"), Studio::Tint(TEXT("hit")) == FStyleColors::AccentRed &&
			Studio::Tint(TEXT("anim")) == FStyleColors::AccentBlue && Studio::Tint(TEXT("combo")) == FStyleColors::AccentGreen);
		const FString Source = TEXT("Skill Slash {\n\n    Name = \"连斩\" // 2 hits\n    Duration = 250ms\n}\n");
		const auto Owner = SNew(SBox);
		const auto Layout = FSlateTextLayout::Create(&Owner.Get(), FTextBlockStyle());
		FSourceText Marshaller;
		Marshaller.SetText(Source, *Layout);
		FString ReadBack;
		Marshaller.GetText(ReadBack, *Layout);
		TestEqual(TEXT("Highlighted text preserves spelling, empty lines and trailing newline"),
			ReadBack.Replace(TEXT("\r"), TEXT("")), Source);
		const auto& Lines = Layout->GetLineModels();
		TestTrue(TEXT("Different runs in the declaration and comment lines"),
			Lines.Num() >= 3 && Lines[0].Runs.Num() > 1 && Lines[2].Runs.Num() > 1);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDockingWorkflow, "DreamSkill.Editor.Workspace.Docking",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDockingWorkflow::RunTest(const FString& Parameters)
	{
		FSources Files;
		if (!Files.Open(*this)) { return false; }
		auto Panel = SNew(SDskWorkspace);
		if (!TestTrue(TEXT("Restore native workspace"), Panel->Open(Files.Root) && Panel->bPanesReady)) { return false; }
		const auto Manager = Panel->PaneManager;
		const FTabId SourceId(TEXT("DreamSkill.Source"));
		const FTabId TimelineId(TEXT("DreamSkill.Timeline"));
		auto SourceTab = Manager->FindExistingLiveTab(SourceId);
		if (!TestTrue(TEXT("Native source and timeline tabs"), SourceTab && Manager->FindExistingLiveTab(TimelineId).IsValid())) { return false; }
		Panel->Reveal(TEXT("Slash.dsk"));
		Panel->Document->Edit(Panel->Document->Text() + TEXT("// retain this draft"));
		Panel->Seek(310);
		SourceTab->RequestCloseTab();
		SourceTab.Reset();
		TestFalse(TEXT("Close only the docked source tab"), Manager->FindExistingLiveTab(SourceId).IsValid());
		Panel->FocusPane(SDskWorkspace::EPane::Source);
		TestTrue(TEXT("Reopen source"), Manager->FindExistingLiveTab(SourceId).IsValid());
		Panel->RestorePanes(true);
		TestTrue(TEXT("Reset restores source and timeline"), Manager->FindExistingLiveTab(SourceId).IsValid() && Manager->FindExistingLiveTab(TimelineId).IsValid());
		TestTrue(TEXT("Reset preserves position and dirty draft"), Panel->PositionMs == 310 && Panel->Document->Dirty()
			&& Panel->Document->Text().EndsWith(TEXT("// retain this draft")));
		Panel->ClosePanes();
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
