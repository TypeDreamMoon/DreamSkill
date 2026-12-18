// Copyright DreamMoon. All Rights Reserved.

#include "DskClipBatch.h"

#include "DskInsertClip.h"
#include "DskWorkspace.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Tests
{
	static bool OpenBatchExample(FAutomationTestBase& Test, FWorkspace& Doc, TArray<FGuid>& Selected)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		FString Error;
		if (!Test.TestTrue(TEXT("Open Training without saving"), Plugin.IsValid()
			&& Doc.Open(Plugin->GetBaseDir() / TEXT("Examples/Training/Training.dsks"), Error) && Doc.Valid())) { return false; }
		const FString File = TEXT("Footwork.dsk");
		FString Draft = Doc.Draft(File).Replace(TEXT("window Link"), TEXT("window Link\n")
			TEXT("                100ms..130ms window Gate // keep me\n            cancel\n                120ms..200ms window Evade"));
		Draft.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
		Draft.ReplaceInline(TEXT("\n"), TEXT("\r\n"));
		if (!Test.TestTrue(TEXT("Prepare local tracks"), Doc.ApplyDraft(File, Draft, Error))) { Test.AddError(Error); return false; }
		const auto* Action = Doc.FindAction(TEXT("Step.Lean"));
		if (!Test.TestTrue(TEXT("Three local statements"), Action && Action->Clips.Num() == 3)) { return false; }
		for (int32 I = 2; I >= 0; --I) { Selected.Add(Action->Clips[I].StableId); }
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBatchPaste, "DreamSkill.Editor.Workspace.ClipBatch.Paste",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBatchPaste::RunTest(const FString& Parameters)
	{
		FWorkspace Doc;
		TArray<FGuid> Selected, Added;
		if (!OpenBatchExample(*this, Doc, Selected)) { return false; }
		const FName Lean = TEXT("Step.Lean"), Pivot = TEXT("Step.Pivot");
		FString Error;
		FClipClipboard Clipboard;
		const FString Before = Doc.Text();
		if (!TestTrue(TEXT("Snapshot shuffled selection"), CopyClips(Doc, Lean, Selected, Clipboard, Error)
			&& Clipboard.Num() == 3 && Doc.Text() == Before)) { return false; }
		TestTrue(TEXT("Failed copy preserves clipboard"), !CopyClips(Doc, Pivot, Selected, Clipboard, Error)
			&& Clipboard.Num() == 3 && !Error.IsEmpty());
		TestTrue(TEXT("Reject the entire paste on a one millisecond overflow"), !PasteClips(Doc, Pivot, 51, Clipboard, Added, Error)
			&& Added.IsEmpty() && !Error.IsEmpty() && Doc.Text() == Before);
		if (!TestTrue(TEXT("Paste into an action without a timeline"), PasteClips(Doc, Pivot, 50, Clipboard, Added, Error)
			&& Added.Num() == 3)) { AddError(Error); return false; }
		const auto* Target = Doc.FindAction(Pivot);
		TestTrue(TEXT("Earliest clip aligns with the cursor, source order and durations survive"),
			Target && Target->Clips.Num() == 3 && Target->Clips[0].StableId == Added[0] && Target->Clips[0].StartMs == 150
			&& Target->Clips[0].EndMs == 350 && Target->Clips[1].StartMs == 50 && Target->Clips[1].EndMs == 80
			&& Target->Clips[2].StartMs == 70 && Target->Clips[2].EndMs == 150 && Target->Clips[2].StableId == Added[2]);
		TestTrue(TEXT("One undo restores the CRLF draft"), Doc.Undo() && Doc.Text().Equals(Before, ESearchCase::CaseSensitive));
		TestTrue(TEXT("Copy into the original action renames only the new windows"),
			PasteClips(Doc, Lean, 0, Clipboard, Added, Error) && Added.Num() == 3 && Doc.FindAction(Lean)->FindWindow(TEXT("Link2"))
			&& Doc.FindAction(Lean)->FindWindow(TEXT("Gate2")) && Doc.FindAction(Lean)->FindWindow(TEXT("Evade2"))
			&& Doc.FindAction(Lean)->Clips[0].StableId == Selected.Last() && Doc.Text().Contains(TEXT("within Link\r\n")));
		TestTrue(TEXT("Delete all pasted tracks as one edit"), DeleteClips(Doc, Lean, Added, Error)
			&& Doc.Text().Equals(Before, ESearchCase::CaseSensitive) && Doc.Undo() && Doc.FindAction(Lean)->Clips.Num() == 6);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBatchDelete, "DreamSkill.Editor.Workspace.ClipBatch.Delete",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBatchDelete::RunTest(const FString& Parameters)
	{
		FWorkspace Doc;
		TArray<FGuid> Selected;
		if (!OpenBatchExample(*this, Doc, Selected)) { return false; }
		const FName State = TEXT("Step.Lean");
		const FString Before = Doc.Text();
		FString Error;
		TestTrue(TEXT("Referenced window prevents the whole deletion"), !DeleteClips(Doc, State, Selected, Error)
			&& !Error.IsEmpty() && Doc.Valid() && Doc.Text().Equals(Before, ESearchCase::CaseSensitive));
		Selected.Pop();
		if (!TestTrue(TEXT("Delete partial and complete tracks together"), DeleteClips(Doc, State, Selected, Error)))
		{
			AddError(Error);
			return false;
		}
		TestTrue(TEXT("Keep comments and surviving track, remove empty track header"),
			Doc.Text().Contains(TEXT("// keep me\r\n")) && !Doc.Text().Contains(TEXT("cancel"))
			&& Doc.FindAction(State)->Clips.Num() == 1 && Doc.FindAction(State)->FindWindow(TEXT("Link")));
		TestTrue(TEXT("Undo all removals at once"), Doc.Undo() && Doc.Text().Equals(Before, ESearchCase::CaseSensitive));
		Selected.Add(FGuid());
		TestTrue(TEXT("Stale selection leaves redo untouched"), !DeleteClips(Doc, State, Selected, Error)
			&& !Error.IsEmpty() && Doc.Undo(true) && Doc.FindAction(State)->Clips.Num() == 1);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBatchAnimation, "DreamSkill.Editor.Workspace.ClipBatch.Animation",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBatchAnimation::RunTest(const FString& Parameters)
	{
		FWorkspace Doc;
		TArray<FGuid> Selected, Added;
		if (!OpenBatchExample(*this, Doc, Selected)) { return false; }
		FClipClipboard Clipboard;
		FGuid Master;
		FString Error;
		const FName Lean = TEXT("Step.Lean"), Pivot = TEXT("Step.Pivot");
		if (!TestTrue(TEXT("Create a master for the clipboard"),
			InsertClip(Doc, Lean, 0, EInsertClip::Animation, TEXT("AS_Test"), TEXT("Body"), Master, Error))) { return false; }
		Selected = {Master};
		if (!TestTrue(TEXT("Copy and undo the source before pasting"),
			CopyClips(Doc, Lean, Selected, Clipboard, Error) && Doc.Undo())) { return false; }
		const FString Before = Doc.Text();
		TestTrue(TEXT("Master cannot start late"), !PasteClips(Doc, Pivot, 10, Clipboard, Added, Error)
			&& !Error.IsEmpty() && Added.IsEmpty() && Doc.Text() == Before);
		TestTrue(TEXT("Detached clipboard still works at zero"),
			PasteClips(Doc, Pivot, 0, Clipboard, Added, Error) && Added.Num() == 1 && Added[0] != Master);
		TestTrue(TEXT("Duplicate master rejected without an extra undo step"),
			!PasteClips(Doc, Pivot, 0, Clipboard, Added, Error) && Added.IsEmpty() && !Error.IsEmpty() && Doc.Undo() && Doc.Text() == Before);
		return !HasAnyErrors();
	}
}
#endif
