// Copyright DreamMoon. All Rights Reserved.

#include "DskInsertClip.h"

#include "DskWorkspace.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Tests
{
	static bool OpenClipExample(FAutomationTestBase& Test, FWorkspace& Doc)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		FString Error;
		return Test.TestTrue(TEXT("Open the Training example in memory"), Plugin.IsValid()
			&& Doc.Open(Plugin->GetBaseDir() / TEXT("Examples/Training/Training.dsks"), Error)
			&& Doc.Valid() && Doc.FindAction(TEXT("Step.Lean")) && Doc.FindAction(TEXT("Step.Pivot")));
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInsertTimelineClip, "DreamSkill.Editor.Workspace.InsertClip.Timeline",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FInsertTimelineClip::RunTest(const FString& Parameters)
	{
		FWorkspace Doc;
		if (!OpenClipExample(*this, Doc)) { return false; }
		const FString File = TEXT("Footwork.dsk");
		const FString Before = Doc.Draft(File);
		const FName Pivot = TEXT("Step.Pivot");
		FGuid Id;
		FString Error;
		if (!TestTrue(TEXT("Create a timeline on the empty action"),
			InsertClip(Doc, Pivot, 340, EInsertClip::Cancel, {}, NAME_None, Id, Error))) { AddError(Error); return false; }
		const auto* Window = Doc.FindAction(Pivot)->FindWindow(TEXT("Evade"));
		TestTrue(TEXT("Range is capped at the action end and the new clip maps to the skill"),
			Window && Window->StartMs == 340 && Window->EndMs == 350 && Doc.Current() == File && Id.IsValid()
			&& Doc.Set().ClipSources.Contains(Id) && Doc.Set().ClipSources.FindChecked(Id).File == File);
		TestTrue(TEXT("One undo restores all bytes"), Doc.Undo() && Doc.Text().Equals(Before, ESearchCase::CaseSensitive) && !Doc.Dirty());
		TestTrue(TEXT("Redo restores the same clip ID"), Doc.Undo(true) && Doc.Set().ClipSources.Contains(Id));

		const FName Lean = TEXT("Step.Lean");
		FString Draft = Doc.Text().Replace(TEXT("window Link"), TEXT("window Link // preserve"));
		Draft.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
		Draft.ReplaceInline(TEXT("\n"), TEXT("\r\n"));
		if (!TestTrue(TEXT("Prepare a CRLF draft"), Doc.ApplyDraft(File, Draft, Error))) { return false; }
		const FGuid Link = Doc.FindAction(Lean)->Clips[0].StableId;
		if (!TestTrue(TEXT("Append a second clip under combo"),
			InsertClip(Doc, Lean, 50, EInsertClip::Combo, {}, NAME_None, Id, Error))) { AddError(Error); return false; }
		TestTrue(TEXT("Reuse the track, preserve the comment, line endings and earlier IDs"),
			Doc.Text().Contains(TEXT("window Link // preserve\r\n                50ms..250ms window Chain\r\n"))
			&& Link != Id && Doc.FindAction(Lean)->Clips[0].StableId == Link && Doc.FindAction(Lean)->Clips.Last().StableId == Id);
		TestTrue(TEXT("Auto-name a second new window"), InsertClip(Doc, Lean, 250, EInsertClip::Combo, {}, NAME_None, Id, Error)
			&& Doc.FindAction(Lean)->FindWindow(TEXT("Chain2")));
		TestTrue(TEXT("Resolve a declared Hit from the unsaved draft"),
			Doc.ApplyDraft(File, Doc.Text().Replace(TEXT("Action Lean"),
				TEXT("Hit Cut {\r\n        Shape = Sphere\r\n        Origin = Self\r\n        Radius = 15cm\r\n    }\r\n    Action Lean")), Error)
			&& InsertClip(Doc, Lean, 80, EInsertClip::Hit, TEXT("Cut"), NAME_None, Id, Error)
			&& Doc.Text().Contains(TEXT("80ms..180ms detect Cut")));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInsertClipExclusive, "DreamSkill.Editor.Workspace.InsertClip.ExclusiveLayer",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FInsertClipExclusive::RunTest(const FString& Parameters)
	{
		FWorkspace Doc;
		if (!OpenClipExample(*this, Doc)) { return false; }
		const FName State = TEXT("Step.Pivot");
		FString Error;
		FGuid Id;
		const FString SetText = Doc.Text().Replace(TEXT("Animation {"), TEXT("Animation {\n        AnimSet = DAS_Rin"))
			.Replace(TEXT("Slot(FullBody,"), TEXT("Slot(FullBody, Exclusive = true,"));
		const FString Draft = Doc.Draft(TEXT("Footwork.dsk")).Replace(TEXT("Duration = 350ms"), TEXT("Duration = 350ms\n        Timeline {}"));
		if (!TestTrue(TEXT("Prepare an empty timeline and an exclusive channel"),
			Doc.ApplyDraft(Doc.Current(), SetText, Error) && Doc.ApplyDraft(TEXT("Footwork.dsk"), Draft, Error))) { AddError(Error); return false; }
		TestTrue(TEXT("Resolve AnimSet and fill an inline timeline"),
			InsertClip(Doc, State, 0, EInsertClip::Animation, TEXT("AnimSet.Attack01"), TEXT("Body"), Id, Error)
			&& Doc.Text().Contains(TEXT("play AnimSet.Attack01 on Body master")));
		TestTrue(TEXT("Exclusive body rejects another channel without recording an edit"),
			!InsertClip(Doc, State, 40, EInsertClip::Animation, TEXT("AS_Arm"), TEXT("RightArm"), Id, Error)
			&& !Error.IsEmpty() && Doc.Undo() && Doc.Text().Equals(Draft, ESearchCase::CaseSensitive));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInsertClipAssets, "DreamSkill.Editor.Workspace.InsertClip.Assets",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FInsertClipAssets::RunTest(const FString& Parameters)
	{
		FWorkspace Doc;
		if (!OpenClipExample(*this, Doc)) { return false; }
		const FName State = TEXT("Step.Pivot");
		FGuid Id;
		FString Error;
		if (!TestTrue(TEXT("Create the master"), InsertClip(Doc, State, 0, EInsertClip::Animation, TEXT("AS_Lean"), TEXT("Body"), Id, Error)
			&& Doc.Text().Contains(TEXT("0ms play AS_Lean on Body master")))) { AddError(Error); return false; }
		const FGuid Master = Id;
		TestTrue(TEXT("Choose a free channel without adding another master"),
			InsertClip(Doc, State, 40, EInsertClip::Animation, TEXT("AS_Arm"), NAME_None, Id, Error)
			&& Id != Master && Doc.Text().Contains(TEXT("sync Independent")));
		TestTrue(TEXT("Undo the layer"), Doc.Undo());
		const FString Original = Doc.Text();
		auto Reject = [&](EInsertClip Kind, int32 Ms, const FString& Resource, FName Channel = NAME_None)
		{
			return !InsertClip(Doc, State, Ms, Kind, Resource, Channel, Id, Error)
				&& !Id.IsValid() && !Error.IsEmpty() && Doc.Valid() && Doc.Text().Equals(Original, ESearchCase::CaseSensitive);
		};
		TestTrue(TEXT("Reject occupied and unbound channels"),
			Reject(EInsertClip::Animation, 50, TEXT("AS_Arm"), TEXT("Body"))
			&& Reject(EInsertClip::Animation, 50, TEXT("AS_Arm"), TEXT("Missing")));
		TestTrue(TEXT("Reject invalid times, symbols, injected statements and unknown hits"),
			Reject(EInsertClip::Combo, -1, {}) && Reject(EInsertClip::Cancel, 350, {})
			&& Reject(EInsertClip::Sound, 50, TEXT("None")) && Reject(EInsertClip::Niagara, 50, TEXT("NS_X\n                60ms spawn NS_Y"))
			&& Reject(EInsertClip::Hit, 40, TEXT("Missing")));
		TestTrue(TEXT("All rejections preserve the redo stack"), Doc.Undo(true) && Doc.Set().ClipSources.Contains(Master));

		const FString BeforeStage = Doc.Text();
		if (!InsertClip(Doc, State, 25, EInsertClip::Niagara, TEXT("NS_Trail"), NAME_None, Id, Error))
		{
			TestTrue(TEXT("Optional DreamStage is absent and the draft is untouched"),
				Error.Contains(TEXT("Install DreamStage")) && Doc.Text() == BeforeStage);
			return !HasAnyErrors();
		}
		TestTrue(TEXT("Compile both presentation tracks using their source symbols"),
			InsertClip(Doc, State, 35, EInsertClip::Sound, TEXT("S_Swing"), NAME_None, Id, Error)
			&& Doc.Set().Stages.Contains(State) && Doc.Text().Contains(TEXT("25ms spawn NS_Trail"))
			&& Doc.Text().Contains(TEXT("35ms sound S_Swing")) && Doc.Set().ClipSources.Contains(Id));
		return !HasAnyErrors();
	}
}
#endif
