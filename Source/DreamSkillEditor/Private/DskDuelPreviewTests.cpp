// Copyright DreamMoon. All Rights Reserved.

#include "DskDuelPreview.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillDefinition.h"
#include "Misc/AutomationTest.h"

namespace UE::DreamSkill::Editor
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskDuelClockTest, "DreamSkill.Editor.Duel.Clock",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskDuelClockTest::RunTest(const FString& Parameters)
	{
		FDreamSkillDefinition Skill;
		auto& Hit = Skill.Hits.AddDefaulted_GetRef();
		Hit.Id = TEXT("Fist");
		Hit.Shape = EDreamSkillHitShape::Sphere;
		Hit.Socket = TEXT("hand_r");
		Hit.RadiusCm = 10;
		Hit.RepeatIntervalMs = 150;
		FDreamSkillAction Action;
		Action.DurationMs = 900;
		auto& Event = Action.HitEvents.AddDefaulted_GetRef();
		Event.Hit = Hit.Id;
		Event.StartMs = 100;
		Event.EndMs = 500;
		Event.EveryMs = 100;
		const FDskDuelTarget Targets[] = {
			{FVector(10, 0, 40), 5, 50}, {FVector(16, 0, 0), 5, 20}, {FVector(-10, 0, 0), 5, 5}
		};
		TArray<double> Calls;
		auto Lookup = [&](double At, FName Socket, FTransform& Out)
		{
			Calls.Add(At);
			Out = FTransform::Identity;
			return Socket == TEXT("hand_r");
		};
		FDskDuelPreview Duel;
		TArray<FDskDuelState> States;
		FString Error;
		if (!TestTrue(TEXT("Precompute overlaps"), Duel.Build(Skill, Action, Targets, Lookup, Error))) { return false; }
		Duel.Sample(99, States);
		if (!TestTrue(TEXT("One result per target"), States.Num() == 3)) { return false; }
		TestTrue(TEXT("Before first sample"), States[0].Count == 0 && States[0].FirstMs < 0. && !States[0].bReacting);
		Duel.Sample(100, States);
		TestTrue(TEXT("Two targets have independent ledgers"), States[0].Count == 1 && States[1].Count == 0 && States[2].Count == 1);
		TestTrue(TEXT("Impact starts on tick"), States[0].bImpact && States[0].ReactionAlpha == 0.f && States[0].Hit == Hit.Id);
		Duel.Sample(250, States);
		TestTrue(TEXT("Interval suppresses second sample but stagger continues"), States[0].Count == 1
			&& !States[0].bImpact && States[0].bReacting && States[0].ReactionAlpha == .5f);
		Duel.Sample(600, States);
		TestTrue(TEXT("Half-open interval and recovery"), States[0].Count == 2 && States[0].FirstMs == 100.
			&& States[0].LastMs == 300. && !States[0].bReacting && States[0].ReactionAlpha == 1.f);
		Duel.Sample(300, States);
		TestTrue(TEXT("Rewind to second impact"), States[0].Count == 2 && States[0].bImpact && States[0].ReactionAlpha == 0.f);
		Duel.Sample(299, States);
		TestTrue(TEXT("No future hit when seeking backwards"), States[0].Count == 1 && States[0].LastMs == 100.);
		TestTrue(TEXT("No pose re-evaluation while scrubbing"), Calls.Num() == 4 && Calls[0] == 100. && Calls.Last() == 400.);

		Hit.RepeatIntervalMs = 0;
		Hit.Samples = 3;
		Event.EveryMs = 0;
		const FDreamSkillHitEvent Second = Event;
		Action.HitEvents.Add(Second);
		Calls.Reset();
		if (!Duel.Build(Skill, Action, Targets, Lookup, Error)) { AddError(Error); return false; }
		Duel.Sample(500, States);
		TestTrue(TEXT("Once per target per event with fractional poses"), States[0].Count == 2 && States[2].Count == 2
			&& Calls.Num() == 6 && FMath::IsNearlyEqual(Calls[2], 100. + 400. / 3.));
		Hit.Samples = 257;
		Calls.Reset();
		TestFalse(TEXT("Oversized schedule rejected"), Duel.Build(Skill, Action, Targets, Lookup, Error));
		Duel.Sample(500, States);
		TestTrue(TEXT("Failure clears cache before looking up poses"), States.IsEmpty() && Calls.IsEmpty() && !Error.IsEmpty());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskDuelGeometryTest, "DreamSkill.Editor.Duel.Geometry",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskDuelGeometryTest::RunTest(const FString& Parameters)
	{
		FDreamSkillDefinition Skill;
		auto& Hit = Skill.Hits.AddDefaulted_GetRef();
		Hit.Id = TEXT("Blade");
		Hit.Origin = TEXT("Self");
		Hit.Shape = EDreamSkillHitShape::Box;
		Hit.HalfExtentCm = FVector(40, 4, 4);
		FDreamSkillAction Action;
		Action.DurationMs = 600;
		auto& Event = Action.HitEvents.AddDefaulted_GetRef();
		Event.Hit = Hit.Id;
		FDskDuelPreview Duel;
		TArray<FDskDuelState> States;
		FString Error;
		const FDskDuelTarget Dummies[] = {
			{FVector(0, 35, 20), 5, 25}, {FVector(8, 44, 0), 5, 5},
			{FVector(44, 0, 0), 5, 5}, {FVector(46, 0, 0), 5, 5}
		};
		FRotator Pose(0, 90, 0);
		auto Root = [&](double, FName Name, FTransform& Out)
		{
			Out = FTransform(Pose, FVector::ZeroVector, FVector(2.));
			return Name == TEXT("Self");
		};
		if (!Duel.Build(Skill, Action, Dummies, Root, Error)) { AddError(Error); return false; }
		Duel.Sample(0, States);
		TestTrue(TEXT("Oriented box, rounded corner miss and scale-independent extent"),
			States[0].Count == 1 && States[1].Count == 0 && States[2].Count == 0);
		Hit.Shape = EDreamSkillHitShape::Capsule;
		Hit.RadiusCm = 5;
		Hit.HalfHeightCm = 40;
		Pose = FRotator(90, 0, 0);
		if (!Duel.Build(Skill, Action, Dummies, Root, Error)) { AddError(Error); return false; }
		Duel.Sample(0, States);
		TestTrue(TEXT("Rotated capsule includes caps in half height"), States[0].Count == 0 && States[2].Count == 1 && States[3].Count == 0);

		Hit.Shape = EDreamSkillHitShape::SocketSweep;
		Hit.From = TEXT("Base");
		Hit.To = TEXT("Tip");
		Event.EndMs = 100;
		const FDskDuelTarget Targets[] = {{FVector::ZeroVector, 5, 20}, {FVector(60, 0, 0), 5, 20}};
		bool bExtend = false;
		auto Blade = [&](double At, FName Name, FTransform& Out)
		{
			const double Reach = bExtend ? 10. + At * .1 : 10.;
			Out = FTransform(FVector(At - 50., Name == Hit.From ? -Reach : Reach, 0));
			return Name == Hit.From || Name == Hit.To;
		};
		for (bool bChanging : {false, true})
		{
			bExtend = bChanging;
			if (!Duel.Build(Skill, Action, Targets, Blade, Error)) { AddError(Error); return false; }
			Duel.Sample(39, States);
			TestEqual(TEXT("No contact before swept crossing"), States[0].Count, 0);
			Duel.Sample(40, States);
			TestTrue(TEXT("Earliest contact inside closing sweep"), States[0].Count == 1
				&& FMath::IsNearlyEqual(States[0].FirstMs, 40., 1.e-6) && FMath::IsNearlyEqual(States[0].Point.X, -5., 1.e-6));
			Duel.Sample(100, States);
			TestEqual(TEXT("Closing endpoint is excluded"), States[1].Count, 0);
		}
		TestFalse(TEXT("Unresolved sockets reject the track"), Duel.Build(Skill, Action, Targets, Root, Error));
		Duel.Sample(100, States);
		TestTrue(TEXT("No stale hits on missing socket"), States.IsEmpty() && Error.Contains(TEXT("Base")));
		return !HasAnyErrors();
	}
}
#endif
