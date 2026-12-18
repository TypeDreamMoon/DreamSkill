// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillDefense.h"
#include "DskLower.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Defense
{
	using EResult = EDreamSkillDefense;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskDefenseDodge, "DreamSkill.Combat.Defense.PerfectDodge",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskDefenseDodge::RunTest(const FString& Parameters)
	{
		const FString Source = TEXT(R"DSK(Skill Dodge {
    Entry = Step
    Action Step {
        Duration = 700ms
        Timeline {
            defense
                80ms..350ms immune Damage.Direct
                100ms..220ms perfect Damage.Direct grant Perfect
        }
        OnGrant Perfect once PerAction {
            Emit(Combat.PerfectDodge)
            Sound(S_Perfect, Hero)
        }
    }
})DSK");
		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Errors;
		FDreamSkillDefinition Skill;
		TArray<Compiler::FIssue> Issues;
		if (!TestTrue(TEXT("Parse defense track"), Lang::Parse(Source, Doc, Errors, TEXT("Dodge.dsk")))
			|| !TestTrue(TEXT("Lower windows and handler"), Compiler::LowerSkill(Doc, 60, Skill, Issues)
				&& Skill.Actions.Num() == 1)) { return false; }

		const auto& Step = Skill.Actions[0];
		const FDreamSkillActionHandle Handle{FGuid::NewGuid(), FGuid::NewGuid(), Step.Id, 1, Skill.Version};
		FDreamSkillDefense Defense;
		int32 Awards = 0;
		const auto Grant = [&](FName Name, const TArray<FString>& Calls)
		{
			++Awards;
			TestTrue(TEXT("Compiled handler calls in source order"), Name == TEXT("Perfect") && Calls.Num() == 2
				&& Calls[0] == TEXT("Emit(Combat.PerfectDodge)") && Calls[1] == TEXT("Sound(S_Perfect, Hero)"));
		};
		const auto Strike = [&](double Ms, bool bBlock = false, bool bParry = false)
		{
			return Defense.Resolve(Step, Handle, Ms, TEXT("Damage.Direct"), bBlock, bParry, Grant);
		};
		TestTrue(TEXT("No early immunity"), Strike(79.999) == EResult::Hit);
		TestTrue(TEXT("Immunity opens over both guards"), Strike(80, true, true) == EResult::Immune);
		TestTrue(TEXT("No early perfect"), Strike(99.999) == EResult::Immune);
		TestTrue(TEXT("No grant for control"), Defense.Resolve(Step, Handle, 150, TEXT("Control.Stagger"),
			true, true, Grant) == EResult::Hit && Awards == 0);
		TestTrue(TEXT("Perfect beats immunity and guards"), Strike(150, true, true) == EResult::Perfect && Awards == 1);
		TestTrue(TEXT("Still defended without a second grant"), Strike(219.999) == EResult::Perfect && Awards == 1);
		TestTrue(TEXT("Only immunity remains"), Strike(220) == EResult::Immune && Strike(349.999) == EResult::Immune);
		TestTrue(TEXT("Immunity closes"), Strike(350) == EResult::Hit);
		TestTrue(TEXT("Parry beats block"), Strike(351, true, true) == EResult::Parry);
		TestTrue(TEXT("Ordinary block"), Strike(352, true) == EResult::Block);
		FDreamSkillDefense LateDodge;
		auto Next = Handle;
		++Next.Generation;
		TestTrue(TEXT("First attack at 220 ms grants no counter"), LateDodge.Resolve(Step, Next, 220,
			TEXT("Damage.Direct"), false, false, Grant) == EResult::Immune && Awards == 1);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskDefenseGeneration, "DreamSkill.Combat.Defense.Generation",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskDefenseGeneration::RunTest(const FString& Parameters)
	{
		FDreamSkillAction Action;
		Action.Id = TEXT("Roll");
		Action.DurationMs = 400;
		auto& Perfect = Action.Clips.AddDefaulted_GetRef();
		Perfect.Track = TEXT("defense");
		Perfect.Verb = TEXT("perfect");
		Perfect.Arguments = TEXT("Damage . Direct   grant   Riposte");
		Perfect.StartMs = 100;
		Perfect.EndMs = 220;
		auto& Immune = Action.Clips.AddDefaulted_GetRef();
		Immune.Track = TEXT("defense");
		Immune.Verb = TEXT("immune");
		Immune.Arguments = TEXT("Control.Stagger");
		Immune.EndMs = 350;

		FDreamSkillDefense Defense;
		FDreamSkillActionHandle Current{FGuid::NewGuid(), FGuid::NewGuid(), Action.Id, 1, 1};
		int32 Awards = 0;
		const auto Grant = [&](FName Name, const TArray<FString>& Calls)
		{
			++Awards;
			TestTrue(TEXT("Named grant even without a handler"), Name == TEXT("Riposte") && Calls.IsEmpty());
		};
		const auto Strike = [&](const FDreamSkillActionHandle& Handle, double Ms)
		{
			return Defense.Resolve(Action, Handle, Ms, TEXT("Damage.Direct"), false, false, Grant);
		};
		TestTrue(TEXT("No award at exclusive end"), Strike(Current, 220) == EResult::Hit && Awards == 0);
		TestTrue(TEXT("Standalone control immunity"), Defense.Resolve(Action, Current, 220, TEXT("Control.Stagger"),
			false, false, Grant) == EResult::Immune);
		const FDreamSkillActionHandle Previous = Current;
		++Current.Generation;
		Defense = {};
		TestTrue(TEXT("Perfect opens at start"), Strike(Current, 100) == EResult::Perfect && Awards == 1);
		TestTrue(TEXT("Previous generation cannot grant"), Strike(Previous, 110) == EResult::Hit && Awards == 1);
		TestTrue(TEXT("Stale sample cannot clear current award"), Strike(Current, 120) == EResult::Perfect && Awards == 1);
		++Current.Generation;
		Defense = {};
		TestTrue(TEXT("Re-entry earns a fresh grant"), Strike(Current, 150) == EResult::Perfect && Awards == 2);
		return !HasAnyErrors();
	}
}
#endif
