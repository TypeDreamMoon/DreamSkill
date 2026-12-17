// Copyright DreamMoon. All Rights Reserved.

#include "DskTimeline.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Compiler::TimeTests
{
	static bool Lower(FAutomationTestBase& Test, const FString& Body, int32 FrameRate,
		FDreamSkillAction& Action, const TCHAR* ExpectedError = nullptr)
	{
		const FString Text = TEXT("Skill Probe {\nAction Cast {\n") + Body + TEXT("\n}\n}");
		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Errors;
		if (!Lang::Parse(Text, Doc, Errors, TEXT("Probe.dsk")))
		{
			Test.AddError(TEXT("Fixture did not parse: ") + Body);
			return false;
		}
		TArray<FIssue> Issues;
		const bool bOk = LowerTimeline(Doc, Doc.Nodes[Doc.Root].Children[0], FrameRate, Action, Issues);
		if (ExpectedError)
		{
			return Test.TestTrue(*FString::Printf(TEXT("Expected %s for %s"), ExpectedError, *Body),
				!bOk && !Issues.IsEmpty() && Issues[0].Diagnostic.Code == ExpectedError
				&& Issues[0].File == TEXT("Probe.dsk") && Issues[0].Diagnostic.Span.Line >= 2);
		}
		return Test.TestTrue(Issues.IsEmpty() ? TEXT("Lower action") : *Issues[0].Diagnostic.Message, bOk && Issues.IsEmpty());
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskClockTest, "DreamSkill.Compiler.Time.Clock",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskClockTest::RunTest(const FString& Parameters)
	{
		FDreamSkillAction Action;
		Action.Id = TEXT("Cast");
		Action.Transitions.AddDefaulted_GetRef().Id = TEXT("Next");
		const FString Body = TEXT("Duration = 60f\nFrameRate = 60\nMarkers {\nImpact = @Lead+1f\nLead = @Start+1f\n}\n")
			TEXT("Timeline {\nhit\n  @Impact..@End-0.2s detect Cut every 3f\n  @Impact+1f detect Cut\n")
			TEXT("combo\n  42%..620ms window Chain\ncancel\n  65%..100% window Evade\n}");
		if (!Lower(*this, Body, 24, Action)
			|| !TestTrue(TEXT("Two hit events and two windows"), Action.HitEvents.Num() == 2 && Action.Windows.Num() == 2)) { return false; }
		TestTrue(TEXT("Action frame rate overrides set"), !Action.bInstant && Action.DurationMs == 1000);
		TestTrue(TEXT("Resolve forward references and round once"), Action.HitEvents[0].StartMs == 33
			&& Action.HitEvents[0].EndMs == 800 && Action.HitEvents[0].EveryMs == 50);
		TestTrue(TEXT("Retain the original resolved anchors"), Action.Markers.FindRef(TEXT("Impact")) == 33 && Action.Markers.FindRef(TEXT("Lead")) == 17);
		TestTrue(TEXT("Point at three frames"), Action.HitEvents[1].StartMs == 50 && Action.HitEvents[1].EndMs == INDEX_NONE);
		TestTrue(TEXT("Left-closed, right-open windows"), Action.Windows[0].Contains(420) && !Action.Windows[0].Contains(620)
			&& Action.Windows[1].Kind == TEXT("cancel") && Action.Windows[1].StartMs == 650 && Action.Windows[1].EndMs == 1000);
		if (!Lower(*this, TEXT("Instant = true"), 0, Action)) { return false; }
		TestTrue(TEXT("Instant clears timed data and retains unrelated fields"), Action.bInstant && Action.DurationMs == 0
			&& Action.Markers.IsEmpty() && Action.Clips.IsEmpty() && Action.Windows.IsEmpty() && Action.HitEvents.IsEmpty()
			&& Action.Id == TEXT("Cast") && Action.Transitions.Num() == 1 && Action.Transitions[0].Id == TEXT("Next"));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskTrackTest, "DreamSkill.Compiler.Time.Tracks",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskTrackTest::RunTest(const FString& Parameters)
	{
		FDreamSkillAction Action;
		const FString Body = TEXT("Duration = 1.2s\nTimeline {\nanim\n  0s play AnimSet.RightSlash on RightArm master\n")
			TEXT("  150ms play AnimSet.LeftCast on LeftArm sync Normalized\n  200ms play AS_FocusFace on Face sync Independent additive\n")
			TEXT("motion\n  0ms..320ms rms Forward distance 320cm curve Ease\n  320ms..0.5s warp Target stop 100cm\n")
			TEXT("projectile\n  33f spawn Shard at Hand_L toward Aim\ndefense\n  100ms..220ms perfect Damage.Direct grant Perfect\n")
			TEXT("control\n  0%..100% moveScale 0.65\nevent\n  900ms apply Shield to Self then emit Combat.Armor\n")
			TEXT("vfx\n  3f spawn NS_Ice at Hero\naudio\n  3f sound S_Ice at Hero\n}");
		if (!Lower(*this, Body, 60, Action)
			|| !TestTrue(TEXT("Every source event produces a clip"), Action.Clips.Num() == 11 && Action.Motions.Num() == 2)) { return false; }
		TestTrue(TEXT("Separate gameplay and presentation clips"), !Action.Clips[0].bPresentation && !Action.Clips[8].bPresentation
			&& Action.Clips[9].bPresentation && Action.Clips[10].bPresentation);
		TestTrue(TEXT("Order and original arguments"), Action.Clips[5].Track == TEXT("projectile") && Action.Clips[5].StartMs == 550
			&& Action.Clips[5].Arguments == TEXT("Shard at Hand_L toward Aim") && Action.Clips[10].StartMs == 50);
		TestTrue(TEXT("RMS and warp can meet at an endpoint"), Action.Motions[0].Source == EDreamSkillMotionSource::RootMotionSource
			&& Action.Motions[0].DistanceCm == 320.f && Action.Motions[0].Curve == TEXT("Ease")
			&& Action.Motions[0].EndMs == Action.Motions[1].StartMs && Action.Motions[1].Source == EDreamSkillMotionSource::Warp
			&& Action.Motions[1].Target == TEXT("Target") && Action.Motions[1].StopDistanceCm == 100.f);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskTimeRejectTest, "DreamSkill.Compiler.Time.Rejections",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskTimeRejectTest::RunTest(const FString& Parameters)
	{
		FDreamSkillAction Action;
		Action.DurationMs = 777;
		const auto RejectTrack = [&](const FString& Track, const TCHAR* Code, int32 Fps = 60)
		{
			Lower(*this, TEXT("Duration = 1s\nTimeline {\n") + Track + TEXT("\n}"), Fps, Action, Code);
		};
		RejectTrack(TEXT("hit\n  @Missing detect Cut"), TEXT("DSK3101"));
		RejectTrack(TEXT("hit\n  @Start-1ms detect Cut"), TEXT("DSK3101"));
		RejectTrack(TEXT("hit\n  1000.1ms detect Cut"), TEXT("DSK3101"));
		RejectTrack(TEXT("hit\n  1f detect Cut"), TEXT("DSK3101"), 0);
		RejectTrack(TEXT("combo\n  10ms..10.1ms window Chain"), TEXT("DSK3101"));
		RejectTrack(TEXT("combo\n  60%..50% window Chain"), TEXT("DSK3101"));
		RejectTrack(TEXT("anim\n  0s play A on Body master\n  2ms play B on Arm master"), TEXT("DSK3102"));
		RejectTrack(TEXT("anim\n  0s play A on Body\n  2ms play B on Body"), TEXT("DSK3102"));
		RejectTrack(TEXT("motion\n  0s..600ms rms Forward distance 1cm\n  550ms..1s warp Target stop 2cm"), TEXT("DSK3102"));
		RejectTrack(TEXT("unknown\n  0s play A"), TEXT("DSK3103"));
		RejectTrack(TEXT("audio\n  0s detect A"), TEXT("DSK3103"));
		RejectTrack(TEXT("hit\n  10ms detect Cut every 2ms"), TEXT("DSK3104"));
		RejectTrack(TEXT("combo\n  0ms..100ms window Chain\ncancel\n  200ms..300ms window Chain"), TEXT("DSK3104"));
		Lower(*this, TEXT("Duration = 1s\nMarkers {\nA = @B\nB = @A\n}"), 60, Action, TEXT("DSK3101"));
		Lower(*this, TEXT("Duration = 1s\nMarkers { Start = 1ms }"), 60, Action, TEXT("DSK3101"));
		Lower(*this, TEXT("Duration = 1s\nInstant = true"), 60, Action, TEXT("DSK3105"));
		TestTrue(TEXT("No partial update on failure"), Action.DurationMs == 777 && Action.Markers.IsEmpty() && Action.Clips.IsEmpty() && Action.Windows.IsEmpty());
		return !HasAnyErrors();
	}
}
#endif
