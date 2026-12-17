// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillDefinition.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::DefinitionTests
{
	static FDreamSkillDefinition SingleAction(FName SkillId, FName Entry, int32 DurationMs)
	{
		FDreamSkillDefinition Skill;
		Skill.SkillId = SkillId;
		Skill.Entry = Entry;
		FDreamSkillAction& Action = Skill.Actions.AddDefaulted_GetRef();
		Action.Id = Entry;
		Action.DurationMs = DurationMs;
		return Skill;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSkillNamedReferences, "DreamSkill.Core.Definition.NamedReferences",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDreamSkillNamedReferences::RunTest(const FString& Parameters)
	{
		FDreamSkillDefinition Skill = SingleAction(TEXT("SwordCombo"), TEXT("A1"), 850);
		Skill.Actions.SetNum(2);
		Skill.Actions[1].Id = TEXT("A2");
		Skill.Actions[1].DurationMs = 900;
		for (FDreamSkillAction& Action : Skill.Actions)
		{
			FDreamSkillWindow& Chain = Action.Windows.AddDefaulted_GetRef();
			Chain.Id = TEXT("Chain");
			Chain.StartMs = 420;
			Chain.EndMs = 620;
			FDreamSkillTransition& Next = Action.Transitions.AddDefaulted_GetRef();
			Next.Id = TEXT("Next");
			Next.Trigger = TEXT("Input.Light");
			Next.Window = Chain.Id;
			Next.Target = Action.Id == Skill.Entry ? TEXT("A2") : TEXT("End");
		}
		FString Error;
		TestTrue(TEXT("Window and transition IDs scoped to each action"), Skill.Validate(Error));
		Skill.Actions.Swap(0, 1);
		Skill.DisplayName = FText::FromString(TEXT("Renamed display"));
		TestTrue(TEXT("Order and display name do not change entry"), Skill.Validate(Error) && Skill.FindAction(Skill.Entry) == &Skill.Actions[1]);
		FDreamSkillAction& First = Skill.Actions[1];
		TestTrue(TEXT("Follow named target after reorder"), Skill.FindAction(First.Transitions[0].Target) == &Skill.Actions[0]);
		TestTrue(TEXT("Resolve source window"), First.FindWindow(First.Transitions[0].Window) == &First.Windows[0]);
		First.Windows[0].Id = TEXT("Renamed");
		TestFalse(TEXT("Cannot borrow the destination window"), Skill.Validate(Error));
		TestTrue(TEXT("Missing reference points to edge"), Error.Contains(TEXT("SwordCombo.A1.Next")));
		First.Windows[0].Id = TEXT("Chain");
		First.Windows[0].EndMs = 420;
		TestFalse(TEXT("No zero-length window"), Skill.Validate(Error));
		First.Windows[0].EndMs = 851;
		TestFalse(TEXT("Window cannot outlive action"), Skill.Validate(Error));
		First.Windows[0].EndMs = 850;
		TestTrue(TEXT("Window may end at action duration"), Skill.Validate(Error) && Error.IsEmpty());
		Skill.Actions[0].Id = TEXT("Renamed");
		TestFalse(TEXT("No implicit retargeting after ID rename"), Skill.Validate(Error));
		First.Transitions[0].Target = TEXT("End");
		Skill.Actions[0].Id = TEXT("a1");
		TestFalse(TEXT("Reject case-insensitive ID collisions"), Skill.Validate(Error));
		Skill.Actions[0].Id = TEXT("End");
		TestFalse(TEXT("End cannot be an action ID"), Skill.Validate(Error));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSkillSetReferences, "DreamSkill.Core.Definition.SkillSet",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDreamSkillSetReferences::RunTest(const FString& Parameters)
	{
		TStrongObjectPtr<UDreamSkillSet> Set(NewObject<UDreamSkillSet>());
		Set->SetId = TEXT("Rin");
		Set->InputBufferMs = 0;
		auto* Sword = NewObject<UDreamSkillAsset>(Set.Get());
		Sword->Definition = SingleAction(TEXT("SwordCombo"), TEXT("A1"), 850);
		Set->Skills.Add(TEXT("Sword"), Sword);
		auto& Edge = Sword->Definition.Actions[0].Transitions.AddDefaulted_GetRef();
		Edge.Id = TEXT("Branch");
		Edge.Trigger = TEXT("Input.Heavy");
		Edge.Target = TEXT("Frost.Slash");

		FString Error;
		TestTrue(TEXT("Qualified target defers to assembly"), Sword->Definition.Validate(Error));
		TestFalse(TEXT("Missing equipped slot"), Set->Validate(Error));
		TestTrue(TEXT("Slot and edge identified"), Error.Contains(TEXT("Rin.Sword.A1.Branch")));
		auto* Frost = NewObject<UDreamSkillAsset>(Set.Get());
		Frost->Definition = SingleAction(TEXT("FrostSlash"), TEXT("Slash"), 1200);
		Set->Skills.Add(TEXT("Frost"), Frost);
		Set->Skills.Add(TEXT("Reserve"), Frost);
		TestTrue(TEXT("Two slots can share a skill, zero input buffer is valid"), Set->Validate(Error) && Error.IsEmpty());
		TestTrue(TEXT("Both slots resolve to the authored definition"), Set->FindSkill(TEXT("Frost")) == &Frost->Definition
			&& Set->FindSkill(TEXT("Reserve")) == &Frost->Definition);
		Edge.Fallback = TEXT("Reserve.Missing");
		TestFalse(TEXT("Check fallback action as well as target"), Set->Validate(Error));
		Edge.Fallback = TEXT("Reserve.Slash");
		TestTrue(TEXT("Resolve cross-slot fallback"), Set->Validate(Error));
		Set->InputBufferMs = -1;
		TestFalse(TEXT("Negative input buffer"), Set->Validate(Error));
		Set->InputBufferMs = 180;
		Set->FrameRate = 0;
		TestFalse(TEXT("Nonpositive frame rate"), Set->Validate(Error));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSkillHitGeometry, "DreamSkill.Core.Definition.HitGeometry",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDreamSkillHitGeometry::RunTest(const FString& Parameters)
	{
		FDreamSkillDefinition Skill = SingleAction(TEXT("SwordCombo"), TEXT("A1"), 850);
		auto& Hit = Skill.Hits.AddDefaulted_GetRef();
		Hit.Id = TEXT("Cut");
		Hit.Shape = EDreamSkillHitShape::SocketSweep;
		Hit.From = TEXT("BladeBase");
		Hit.To = TEXT("BladeTip");
		Hit.RadiusCm = 8.f;
		Hit.Samples = 5;
		FString Error;
		TestTrue(TEXT("Sword sweep"), Skill.Validate(Error));
		Hit.To = Hit.From;
		TestFalse(TEXT("Distinct sweep endpoints"), Skill.Validate(Error));
		Hit.Shape = EDreamSkillHitShape::Box;
		Hit.Socket = TEXT("Weapon_R");
		Hit.HalfExtentCm = FVector(16, 28, 70);
		TestTrue(TEXT("Box with three half extents"), Skill.Validate(Error));
		Hit.HalfExtentCm.Z = 0;
		TestFalse(TEXT("Degenerate box"), Skill.Validate(Error));
		Hit.Shape = EDreamSkillHitShape::Capsule;
		Hit.RadiusCm = 35.f;
		Hit.HalfHeightCm = 95.f;
		TestTrue(TEXT("Capsule at socket"), Skill.Validate(Error));
		Hit.HalfHeightCm = 34.f;
		TestFalse(TEXT("Half height below radius"), Skill.Validate(Error));
		Hit.Shape = EDreamSkillHitShape::Sphere;
		Hit.Origin = TEXT("Self");
		TestFalse(TEXT("Ambiguous sphere placement"), Skill.Validate(Error));
		Hit.Socket = NAME_None;
		TestTrue(TEXT("Sphere at origin"), Skill.Validate(Error));
		Hit.Samples = 0;
		TestFalse(TEXT("At least one sample"), Skill.Validate(Error));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSkillSampling, "DreamSkill.Core.Definition.HitEvents",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDreamSkillSampling::RunTest(const FString& Parameters)
	{
		FDreamSkillDefinition Skill = SingleAction(TEXT("BossPhase"), TEXT("Slam"), 1500);
		FDreamSkillAction& Slam = Skill.Actions[0];
		auto& Event = Slam.HitEvents.AddDefaulted_GetRef();
		Event.Id = TEXT("Impact");
		Event.Hit = TEXT("Quake");
		Event.StartMs = 400;
		Event.EndMs = 1150;
		Event.EveryMs = 125;
		FString Error;
		TestFalse(TEXT("Unknown hit reference"), Skill.Validate(Error));
		auto& Hit = Skill.Hits.AddDefaulted_GetRef();
		Hit.Id = Event.Hit;
		Hit.Origin = TEXT("Self");
		Hit.RadiusCm = 950.f;
		Hit.RepeatIntervalMs = 250;
		TestTrue(TEXT("Sampling and per-target repeat intervals can differ"), Skill.Validate(Error) && Skill.FindHit(Event.Hit) == &Hit);
		Hit.RepeatIntervalMs = -1;
		TestFalse(TEXT("Negative repeat interval"), Skill.Validate(Error));
		Hit.RepeatIntervalMs = 0;
		Event.EndMs = Event.StartMs;
		TestFalse(TEXT("Zero-length range"), Skill.Validate(Error));
		Event.EndMs = INDEX_NONE;
		TestFalse(TEXT("Point cannot request recurring samples"), Skill.Validate(Error));
		Event.EveryMs = 0;
		TestTrue(TEXT("Single impact"), Skill.Validate(Error));
		const FDreamSkillHitEvent Copy = Event;
		Slam.HitEvents.Add(Copy);
		TestFalse(TEXT("Reject duplicate persistent event IDs"), Skill.Validate(Error));
		Slam.HitEvents.Last().Id = TEXT("Second");
		TestTrue(TEXT("Reuse one hit definition across events"), Skill.Validate(Error));
		Slam.bInstant = true;
		Slam.DurationMs = 0;
		for (auto& Impact : Slam.HitEvents) { Impact.StartMs = 0; }
		TestFalse(TEXT("An instant action has no timed hit events"), Skill.Validate(Error));
		Slam.HitEvents.Reset();
		TestTrue(TEXT("Instant action with no timeline"), Skill.Validate(Error));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSkillMotionOwnership, "DreamSkill.Core.Definition.Motion",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDreamSkillMotionOwnership::RunTest(const FString& Parameters)
	{
		FDreamSkillDefinition Skill = SingleAction(TEXT("FrostSlash"), TEXT("Slash"), 1200);
		auto& Motions = Skill.Actions[0].Motions;
		Motions.SetNum(2);
		Motions[0].EndMs = 350;
		auto& Other = Motions[1];
		Other.StartMs = 100;
		Other.EndMs = 350;
		Other.Source = EDreamSkillMotionSource::Warp;
		Other.StopDistanceCm = 100.f;
		FString Error;
		TestFalse(TEXT("Warp requires a target"), Skill.Validate(Error));
		Other.Target = TEXT("Target");
		TestTrue(TEXT("Warp can correct root motion"), Skill.Validate(Error));
		Other.Source = EDreamSkillMotionSource::RootMotionSource;
		Other.Target = TEXT("Forward");
		Other.DistanceCm = 320.f;
		TestFalse(TEXT("Two writers on the same axis"), Skill.Validate(Error));
		Other.Axes = 4;
		TestTrue(TEXT("Independent Z and XY movement"), Skill.Validate(Error));
		Other.Axes = 1;
		Other.StartMs = 350;
		Other.EndMs = 700;
		TestTrue(TEXT("Adjacent half-open requests"), Skill.Validate(Error));
		Other.StartMs = 349;
		TestFalse(TEXT("One millisecond of shared X"), Skill.Validate(Error));
		Motions.Swap(0, 1);
		TestFalse(TEXT("Source order cannot resolve the conflict"), Skill.Validate(Error));
		return true;
	}
}
#endif
