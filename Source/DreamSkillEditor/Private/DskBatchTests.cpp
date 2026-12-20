// Copyright DreamMoon. All Rights Reserved.

#include "DskBatch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Editor::Tests
{
	using namespace Batch;

	static bool OpenBatchDraft(FWorkspace& Doc, const TCHAR* Example, FString& Error)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		return Plugin && Doc.Open(Plugin->GetBaseDir() / TEXT("Examples") / Example, Error) && Doc.Valid();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBatchRenameTest, "DreamSkill.Editor.Batch.Rename",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBatchRenameTest::RunTest(const FString&)
	{
		FWorkspace Doc;
		FString Report;
		if (!OpenBatchDraft(Doc, TEXT("Training/Training.dsks"), Report)) { AddError(TEXT("Cannot open Training")); return false; }
		const FString Skill = TEXT("Footwork.dsk"), Routes = TEXT("Footwork.dtr"), Set = TEXT("Training.dsks");
		const FString Source = Doc.Draft(Skill).Replace(TEXT("within Link"), TEXT("within Link else Lean // Lean"))
			.Replace(TEXT("\r\n"), TEXT("\n")).Replace(TEXT("\n"), TEXT("\r\n"));
		const FString Tree = Doc.Draft(Routes).Replace(TEXT("Begin from Idle"),
			TEXT("Override Step.Lean.LinkStep -> Step.Pivot on Input.Step within Link priority High else Step.Lean // Step.Lean\n")
			TEXT("        Begin from Idle"));
		if (!Doc.ApplyDraft(Skill, Source, Report) || !Doc.ApplyDraft(Routes, Tree, Report)) { AddError(Report); return false; }
		const FString Original = Doc.Set().Fingerprint;
		FPlan Plan;
		FSelection Sel;
		Sel.State = TEXT("Step.Lean");
		for (const TCHAR* Bad : {TEXT("pIvOt"), TEXT("End"), TEXT("A }"), TEXT("None")})
		{
			Sel.Name = Bad;
			TestTrue(TEXT("Invalid or duplicate action blocked before edits"),
				!Plan.Prepare(Doc, EOperation::RenameAction, Sel, {}, Report) && !Report.IsEmpty() && !Plan.Ready());
		}
		Sel.Name = TEXT("Crouch");
		if (!Plan.Prepare(Doc, EOperation::RenameAction, Sel, {}, Report) || Doc.Set().Fingerprint != Original ||
			!Plan.Apply(Doc, Report)) { AddError(Report); return false; }
		TestTrue(TEXT("Entry, local fallback, override source and fallback, external destination, comments"),
			Doc.Draft(Skill).Contains(TEXT("Entry = Crouch\r\n")) && Doc.Draft(Skill).Contains(TEXT("else Crouch // Lean"))
			&& Doc.Draft(Routes).Contains(TEXT("Override Step.Crouch.LinkStep")) && Doc.Draft(Routes).Contains(TEXT("else Step.Crouch // Step.Lean"))
			&& Doc.Draft(Routes).Contains(TEXT("Begin from Idle -> Step.Crouch on Input.Step")));
		TestTrue(TEXT("Undo restores drafts byte-for-byte before redo"),
			Doc.Undo() && Doc.Set().Fingerprint == Original && Doc.Draft(Skill).Equals(Source, ESearchCase::CaseSensitive)
			&& Doc.Draft(Routes).Equals(Tree, ESearchCase::CaseSensitive) && Doc.Undo(true) && Doc.FindAction(TEXT("Step.Crouch")));
		Sel.State = TEXT("Step.Pivot");
		Sel.Name = TEXT("Turn");
		if (!Plan.Prepare(Doc, EOperation::RenameAction, Sel, {}, Report) || !Plan.Apply(Doc, Report)) { AddError(Report); return false; }
		TestTrue(TEXT("Shadowed local transition and active override both updated"), Doc.Draft(Skill).Contains(TEXT("LinkStep -> Turn on Input.Step"))
			&& Doc.Draft(Routes).Contains(TEXT("LinkStep -> Step.Turn on Input.Step")) && Doc.Undo());
		Sel.Name = TEXT("Evade");
		if (!Plan.Prepare(Doc, EOperation::RenameSlot, Sel, {}, Report) || !Plan.Apply(Doc, Report)) { AddError(Report); return false; }
		TestTrue(TEXT("Slot affects tree but not input bindings or skill name"), Doc.Draft(Set).Contains(TEXT("Evade = Footwork"))
			&& Doc.Draft(Set).Contains(TEXT("IA_Step = Input.Step")) && Doc.Draft(Routes).Contains(TEXT("Override Evade.Crouch.LinkStep -> Evade.Pivot on Input.Step"))
			&& Doc.FindAction(TEXT("Evade.Crouch")) && Doc.MatchesDisk(Set) && Doc.MatchesDisk(Routes) && Doc.MatchesDisk(Skill));
		TestTrue(TEXT("Undo both transactions separately"), Doc.Undo() && !Doc.Dirty(Set) && Doc.Undo() && Doc.Set().Fingerprint == Original);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBatchTargetsTest, "DreamSkill.Editor.Batch.CrossSkill",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBatchTargetsTest::RunTest(const FString&)
	{
		FWorkspace Doc;
		FString Report;
		if (!OpenBatchDraft(Doc, TEXT("Sandbox/Sandbox.dsks"), Report)) { AddError(TEXT("Cannot open Sandbox")); return false; }
		const FString File = TEXT("GuardStrike.dsk");
		const FString Draft = Doc.Draft(File).Replace(TEXT("detect Edge"), TEXT("detect Edge\n            combo\n")
			TEXT("                50ms..150ms window Link\n            cancel\n                150ms..250ms window Roll"));
		if (!Doc.ApplyDraft(File, Draft, Report)) { AddError(Report); return false; }
		FSelection Sel;
		Sel.State = TEXT("Strike.Swing");
		Sel.Targets = {TEXT("Bolt.Shoot"), Sel.State};
		const auto* Source = Doc.FindAction(Sel.State);
		if (!TestTrue(TEXT("Three local clips"), Source && Source->Clips.Num() == 3)) { return false; }
		FClipboard Clipboard;
		FPlan Plan;
		Sel.Clips = {Source->Clips[0].StableId};
		TestTrue(TEXT("Reject cross-skill hit missing local declaration"), Clipboard.Copy(Doc, Sel, Report)
			&& !Plan.Prepare(Doc, EOperation::Paste, Sel, Clipboard, Report) && Report.Contains(TEXT("Edge")));
		Sel.Clips = {Source->Clips[2].StableId, Source->Clips[1].StableId};
		if (!Clipboard.Copy(Doc, Sel, Report)) { AddError(Report); return false; }
		const FString Before = Doc.Set().Fingerprint;
		Sel.Milliseconds = 300;
		TestTrue(TEXT("Second target overflows after first fits, neither changes"), !Plan.Prepare(Doc, EOperation::Paste, Sel, Clipboard, Report)
			&& !Plan.Ready() && Doc.Set().Fingerprint == Before && Report.Contains(TEXT("Strike.Swing")));
		Sel.Milliseconds = 10;
		if (!Plan.Prepare(Doc, EOperation::Paste, Sel, Clipboard, Report) || Doc.Set().Fingerprint != Before
			|| !Plan.Apply(Doc, Report)) { AddError(Report); return false; }
		TestTrue(TEXT("Multi-file paste preserves bindings and suffixes colliding windows"), Doc.FindAction(Sel.State)->FindWindow(TEXT("Link2"))
			&& Doc.FindAction(TEXT("Bolt.Shoot"))->FindWindow(TEXT("Roll")) && Doc.MatchesDisk(File) && Doc.MatchesDisk(TEXT("ArcBolt.dsk")));
		const FString After = Doc.Set().Fingerprint;
		TestTrue(TEXT("Undo both files, failed preflight keeps redo"), Doc.Undo() && Doc.Set().Fingerprint == Before);
		Sel.Name = TEXT("bolt");
		TestTrue(TEXT("Duplicate slot"), !Plan.Prepare(Doc, EOperation::RenameSlot, Sel, Clipboard, Report) && !Report.IsEmpty()
			&& Doc.Undo(true) && Doc.Set().Fingerprint == After && Doc.Undo());
		for (EOperation Op : {EOperation::Shift, EOperation::Delete})
		{
			if (!Plan.Prepare(Doc, Op, Sel, Clipboard, Report) || !Plan.Apply(Doc, Report)) { AddError(Report); return false; }
			TestTrue(TEXT("Group edit and undo"), Doc.Set().Fingerprint != Before && Doc.Undo() && Doc.Set().Fingerprint == Before);
		}
		TestTrue(TEXT("Stale review cannot overwrite an intervening draft"),
			Plan.Prepare(Doc, EOperation::Shift, Sel, Clipboard, Report) && Doc.ApplyDraft(File, Draft + TEXT("// user draft\n"), Report)
			&& !Plan.Apply(Doc, Report) && Doc.Text().Contains(TEXT("// user draft")) && Doc.Undo());
		TestTrue(TEXT("Reopening even the same document invalidates clipboard and prepared changes"),
			Plan.Prepare(Doc, EOperation::Shift, Sel, Clipboard, Report) && OpenBatchDraft(Doc, TEXT("Sandbox/Sandbox.dsks"), Report)
			&& Doc.ApplyDraft(File, Draft, Report) && Doc.Set().Fingerprint == Before && !Plan.Apply(Doc, Report)
			&& !Plan.Prepare(Doc, EOperation::Paste, Sel, Clipboard, Report));
		return !HasAnyErrors();
	}
}
#endif
