// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillEligibility.h"
#include "DreamSkillBackend.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"
#include <limits>

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Eligibility
{
	static FDreamSkillDefinition Armor()
	{
		FDreamSkillDefinition Skill;
		Skill.SkillId = TEXT("IceArmor");
		Skill.bPassive = true;
		Skill.Trigger.Add(TEXT("On"), TEXT("Combat.Damaged"));
		Skill.Trigger.Add(TEXT("When"), TEXT("Event.Target == Self && Event.FinalDamage > 0 && !HasTag(Self, State.Dead)"));
		Skill.Trigger.Add(TEXT("Chance"), TEXT("0.25"));
		Skill.Trigger.Add(TEXT("Dedup"), TEXT("Event.Id"));
		return Skill;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillRequirementChecks, "DreamSkill.Runtime.Eligibility.Require",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillRequirementChecks::RunTest(const FString& Parameters)
	{
		const UDreamSkillBackend& Backend = *GetDefault<UDreamSkillBackend>();
		FDreamSkillEligibility Gate;
		FDreamSkillDefinition Skill;
		Skill.SkillId = TEXT("FrostSlash");
		Skill.BlockedTagNames = {TEXT("State.Dead"), TEXT("State.Stunned"), TEXT("State.Silenced")};
		Skill.Requirements.Add(TEXT("Blocked"), TEXT("[State.Dead, State.Stunned, State.Silenced]"));
		Skill.Requirements.Add(TEXT("Target"), TEXT("Enemy"));
		Skill.Requirements.Add(TEXT("MaxDistance"), TEXT("450cm"));
		FDreamSkillContext Context;
		auto Check = [&]() { return Gate.Check(Skill, Context, Backend); };
		Context.DistanceCm = 450;
		TestTrue(TEXT("missing enemy"), Check() == TEXT("Target"));
		Context.TargetKind = TEXT("Enemy");
		TestTrue(TEXT("maximum inclusive and repeatable"), Check().IsNone() && Check().IsNone());
		Context.DistanceCm = 450.01;
		TestTrue(TEXT("outside range"), Check() == TEXT("Distance"));
		Context.DistanceCm = -1;
		TestTrue(TEXT("missing range"), Check() == TEXT("Distance"));
		Context.DistanceCm = std::numeric_limits<double>::quiet_NaN();
		TestTrue(TEXT("nonfinite range"), Check() == TEXT("Distance"));
		Context.DistanceCm = 100;
		Context.Tags.Add(TEXT("State.Stunned.Heavy"));
		TestTrue(TEXT("blocked parent tag"), Check() == TEXT("Blocked"));
		Context.Tags.Reset();
		Context.Tags.Add(TEXT("State.StunnedRecovery"));
		TestTrue(TEXT("only full tag segments match"), Check().IsNone());
		Skill.Requirements.Add(TEXT("MaxDistance"), TEXT("450cm/s"));
		TestTrue(TEXT("invalid distance units"), Check() == TEXT("UnsupportedRequirement"));

		Skill.SkillId = TEXT("BossPhase");
		Skill.BlockedTagNames = {TEXT("State.Dead"), TEXT("State.PhaseTwo")};
		Skill.Requirements.Reset();
		Skill.Requirements.Add(TEXT("When"), TEXT("Caster.HP / Caster.MaxHP <= 0.5"));
		Context.HP = 50;
		Context.MaxHP = 100;
		TestTrue(TEXT("half health included"), Check().IsNone());
		Context.HP = 50.01;
		TestTrue(TEXT("above threshold"), Check() == TEXT("Condition"));
		Context.MaxHP = 0;
		TestTrue(TEXT("invalid maximum"), Check() == TEXT("Condition"));
		Context.MaxHP = 100;
		Context.HP = 10;
		Context.Tags.Add(TEXT("State.PhaseTwo"));
		TestTrue(TEXT("phase already entered"), Check() == TEXT("Blocked"));
		Context.Tags.Reset();
		Skill.Requirements.Add(TEXT("When"), TEXT("ProjectPredicate(Self)"));
		TestTrue(TEXT("unknown guard fails closed"), Check() == TEXT("UnsupportedRequirement"));
		Context.Evaluate = [](const FString& Text) { return Text == TEXT("ProjectPredicate(Self)"); };
		TestTrue(TEXT("project supplies predicate"), Check().IsNone());
		Skill.Requirements.Add(TEXT("Unexpected"), TEXT("true"));
		TestTrue(TEXT("predicate cannot bypass unknown requirement"), Check() == TEXT("UnsupportedRequirement"));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillPassiveFilter, "DreamSkill.Runtime.Eligibility.Passive",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillPassiveFilter::RunTest(const FString& Parameters)
	{
		const UDreamSkillBackend& Backend = *GetDefault<UDreamSkillBackend>();
		FDreamSkillEligibility Gate;
		FDreamSkillDefinition Skill = Armor();
		FDreamSkillContext Context;
		auto Filter = [&](double Roll) { return Gate.Trigger(Skill, Context, Backend, Roll); };
		TestTrue(TEXT("unrelated event ignored"), Filter(0.10) == TEXT("EventMismatch"));
		Context.Event = TEXT("Combat.Damaged");
		TestTrue(TEXT("ID required"), Filter(0.10) == TEXT("InvalidEventId"));
		Context.EventId = FGuid::NewGuid();
		Context.FinalDamage = 10;
		TestTrue(TEXT("another target"), Filter(0.10) == TEXT("Condition"));
		Context.bSelfTarget = true;
		Context.FinalDamage = 0;
		TestTrue(TEXT("absorbed damage"), Filter(0.10) == TEXT("Condition"));
		Context.FinalDamage = 10;
		Context.Tags.Add(TEXT("State.Dead"));
		TestTrue(TEXT("dead owner"), Filter(0.10) == TEXT("Condition"));
		Context.Tags.Reset();
		TestTrue(TEXT("invalid sample rejected"), Filter(1.0) == TEXT("InvalidRoll"));
		TestTrue(TEXT("first eligible damage"), Filter(0.10).IsNone());
		++Skill.Version;
		TestTrue(TEXT("replay across versions"), Filter(0.10) == TEXT("DuplicateEvent"));
		FDreamSkillEligibility Peer;
		TestTrue(TEXT("distinct owner"), Peer.Trigger(Skill, Context, Backend, 0.10).IsNone());
		Skill.SkillId = TEXT("OtherArmor");
		TestTrue(TEXT("distinct skill"), Filter(0.10).IsNone());
		Skill.SkillId = TEXT("IceArmor");
		Context.EventId = FGuid::NewGuid();
		TestTrue(TEXT("miss"), Filter(0.80) == TEXT("Chance"));
		TestTrue(TEXT("miss cannot reroll"), Filter(0.10) == TEXT("DuplicateEvent"));
		Context.EventId = FGuid::NewGuid();
		TestTrue(TEXT("strict threshold"), Filter(0.25) == TEXT("Chance"));
		Context.EventId = FGuid::NewGuid();
		Skill.Trigger.Add(TEXT("Chance"), TEXT("0.25junk"));
		TestTrue(TEXT("malformed probability"), Filter(0.10) == TEXT("UnsupportedTrigger"));
		Skill.Trigger.Add(TEXT("Chance"), TEXT("1"));
		Skill.Trigger.Add(TEXT("When"), TEXT("Custom()"));
		TestTrue(TEXT("unsupported condition"), Filter(0.10) == TEXT("UnsupportedTrigger"));
		Context.Evaluate = [](const FString& Text) { return Text == TEXT("Custom()"); };
		TestTrue(TEXT("delegated condition"), Filter(0.99).IsNone());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillPassiveHistory, "DreamSkill.Runtime.Eligibility.EventHistory",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillPassiveHistory::RunTest(const FString& Parameters)
	{
		const UDreamSkillBackend& Backend = *GetDefault<UDreamSkillBackend>();
		FDreamSkillEligibility Gate;
		const FDreamSkillDefinition Skill = Armor();
		FDreamSkillContext Context;
		Context.Event = TEXT("Combat.Damaged");
		Context.FinalDamage = 1;
		Context.bSelfTarget = true;
		auto Send = [&](uint32 Index)
		{
			Context.EventId = FGuid(0, 0, 0, Index);
			return Gate.Trigger(Skill, Context, Backend, 0.1);
		};
		constexpr uint32 Limit = FDreamSkillEligibility::HistoryCapacity;
		for (uint32 Index = 1; Index <= Limit; ++Index)
		{
			if (!Send(Index).IsNone()) { AddError(TEXT("Distinct event rejected while filling history.")); return false; }
		}
		TestTrue(TEXT("oldest retained at capacity"), Send(1) == TEXT("DuplicateEvent"));
		TestTrue(TEXT("new event evicts oldest"), Send(Limit + 1).IsNone());
		TestTrue(TEXT("second oldest remains"), Send(2) == TEXT("DuplicateEvent"));
		TestTrue(TEXT("duplicate did not refresh arrival order"), Send(1).IsNone());
		TestTrue(TEXT("ring wraps and retains recent events"), Send(Limit + 1) == TEXT("DuplicateEvent"));
		return true;
	}
}
#endif
