// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillInput.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Input
{
	static FDreamSkillActionHandle MakeSource()
	{
		return {FGuid::NewGuid(), FGuid::NewGuid(), TEXT("A1"), 1, 12};
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillInputWindowTest, "DreamSkill.Runtime.Input.Window",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillInputWindowTest::RunTest(const FString& Parameters)
	{
		FDreamSkillInput Input;
		Input.Reset(180);
		const auto A1 = MakeSource();
		auto InChain = [&](int64 Previous, int64 Now)
		{
			return Input.Commands().Num() == 1 && Input.Matches(Input.Commands()[0], Previous, Now, 420, 620);
		};
		const uint64 Early = Input.Push(TEXT("Input.Heavy"), 240, A1);
		TestFalse(TEXT("expires exactly at open"), InChain(0, 420));
		Input.EndRound(420, A1);
		TestTrue(TEXT("expired removed"), Input.Commands().IsEmpty() && !Input.Consume(Early));

		Input.Reset(180);
		const uint64 Heavy = Input.Push(TEXT("Input.Heavy"), 300, A1);
		TestFalse(TEXT("before open"), InChain(0, 419));
		Input.EndRound(419, A1);
		TestTrue(TEXT("first contact"), InChain(419, 420));
		TestTrue(TEXT("hitch crosses both command and window"), InChain(419, 700));
		Input.Tried(Heavy);
		Input.EndRound(420, A1);
		TestTrue(TEXT("recovered before expiry"), InChain(420, 450));
		TestFalse(TEXT("retry exactly at expiry"), InChain(420, 480));
		TestFalse(TEXT("retry cannot reuse old contact"), InChain(420, 700));
		Input.EndRound(480, A1);
		TestTrue(TEXT("rejected input expired"), Input.Commands().IsEmpty());
		Input.Push(TEXT("Input.Heavy"), 620, A1);
		TestFalse(TEXT("window already closed"), InChain(600, 620));
		Input.Clear();
		Input.Push(TEXT("Input.Heavy"), MAX_int64 - 20, A1);
		TestTrue(TEXT("lifetime arithmetic near int64 limit"), Input.Commands().Num() == 1
			&& Input.Matches(Input.Commands()[0], MAX_int64 - 30, MAX_int64 - 1, 0, MAX_int64));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillInputPhasesTest, "DreamSkill.Runtime.Input.Phases",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillInputPhasesTest::RunTest(const FString& Parameters)
	{
		FDreamSkillInput Input;
		Input.Reset(180);
		auto Draw = MakeSource();
		Draw.ActionId = TEXT("Draw");
		auto Hold = Draw;
		Hold.ActionId = TEXT("Hold");
		++Hold.Generation;
		TestTrue(TEXT("no orphan release"), Input.Push(TEXT("Input.Bow.Released"), 0, {}) == 0);
		const uint64 Press = Input.Push(TEXT("Input.Bow"), 0, {});
		TestTrue(TEXT("consume only once"), Press && Input.Consume(Press) && !Input.Consume(Press));
		Input.EndRound(0, Draw);
		Input.EndRound(300, Hold);
		const uint64 Release = Input.Push(TEXT("Input.Bow.Released"), 900, Hold);
		if (!TestTrue(TEXT("release after action change"), Release > Press && Input.Commands().Num() == 1)) return false;
		const FDreamSkillCommand& Command = Input.Commands()[0];
		TestTrue(TEXT("same press but current source"), Command.PressId == Press && Command.Phase == EDreamSkillInputPhase::Released
			&& Command.Trigger == TEXT("Input.Bow.Released") && Command.Source == Hold);
		TestTrue(TEXT("one release per hold"), Input.Push(TEXT("Input.Bow.Released"), 901, Hold) == 0);
		const uint64 Light = Input.Push(TEXT("Input.Light"), 910, Hold);
		const uint64 Newer = Input.Push(TEXT("Input.Light"), 910, Hold);
		TestTrue(TEXT("latest tap wins even at same time"), Newer > Light && Light > Release && !Input.Consume(Light));
		TestTrue(TEXT("unrelated release retained"), Input.Commands().Num() == 2 && Input.Consume(Release));
		++Hold.Generation;
		Input.EndRound(911, Hold);
		TestTrue(TEXT("same action re-entry invalidates old command"), Input.Commands().IsEmpty());
		Input.Clear();
		TestTrue(TEXT("clear also clears physical hold"), Input.Push(TEXT("Input.Light.Released"), 920, Hold) == 0);
		TestTrue(TEXT("clear cannot reuse old IDs"), Input.Push(TEXT("Input.Light"), 920, Hold) > Newer);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillInputRoundTest, "DreamSkill.Runtime.Input.Round",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillInputRoundTest::RunTest(const FString& Parameters)
	{
		FDreamSkillInput Input;
		Input.Reset(0);
		const auto A1 = MakeSource();
		Input.Push(TEXT("Input.Light"), 420, A1);
		if (!TestEqual(TEXT("point event"), Input.Commands().Num(), 1)) return false;
		TestTrue(TEXT("zero buffer at open"), Input.Matches(Input.Commands()[0], 400, 440, 420, 620));
		TestFalse(TEXT("zero buffer cannot wait for open"), Input.Matches(Input.Commands()[0], 400, 440, 421, 620));
		Input.EndRound(440, A1);
		TestTrue(TEXT("gone before another round at the same timestamp"), Input.Commands().IsEmpty());

		Input.Reset(180);
		Input.Push(TEXT("AI.PhaseTwo"), 500, A1);
		Input.Push(TEXT("Combat.Death"), 500, A1);
		if (!TestEqual(TEXT("signals are distinct"), Input.Commands().Num(), 2)) return false;
		for (const FDreamSkillCommand& Command : Input.Commands())
		{
			TestTrue(TEXT("ordinary signal eligible in dispatch"), Command.Phase == EDreamSkillInputPhase::Signal
				&& !Command.PressId && Input.Matches(Command, 490, 500, 0, MAX_int64));
		}
		Input.EndRound(500, A1);
		TestTrue(TEXT("signals do not linger"), Input.Commands().IsEmpty());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillInputPendingTest, "DreamSkill.Runtime.Input.Reservation",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillInputPendingTest::RunTest(const FString& Parameters)
	{
		FDreamSkillInput Input;
		Input.Reset(180);
		const auto A1 = MakeSource();
		const uint64 Pending = Input.Push(TEXT("Input.Heavy"), 300, A1);
		Input.EndRound(420, A1, Pending);
		TestTrue(TEXT("pending cannot be redispatched"), Input.Commands().Num() == 1
			&& !Input.Matches(Input.Commands()[0], 420, 425, 420, 620));
		Input.EndRound(430, A1);
		TestTrue(TEXT("released on rejection, retry while valid"), Input.Commands().Num() == 1
			&& Input.Commands()[0].bTried && Input.Matches(Input.Commands()[0], 430, 450, 420, 620));
		Input.EndRound(450, A1, Pending);
		Input.EndRound(600, A1, Pending);
		TestTrue(TEXT("late commit consumes exactly once"), Input.Consume(Pending) && !Input.Consume(Pending));

		const uint64 Previous = Input.Push(TEXT("Input.Light"), 650, A1);
		Input.EndRound(650, A1, Previous);
		const uint64 Latest = Input.Push(TEXT("Input.Light"), 660, A1);
		TestTrue(TEXT("pending tap plus fresh tap"), Input.Commands().Num() == 2);
		Input.EndRound(670, A1);
		TestTrue(TEXT("rejected older tap superseded"), Input.Commands().Num() == 1 && Input.Commands()[0].Id == Latest);
		Input.EndRound(680, A1, Latest);
		Input.EndRound(690, MakeSource(), Latest);
		TestTrue(TEXT("old cast cannot keep reservation"), !Input.Consume(Latest) && Input.Commands().IsEmpty());
		return true;
	}
}
#endif
