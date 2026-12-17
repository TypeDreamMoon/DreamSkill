// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillArbitration.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Arbitration
{
	using EPriority = EDreamSkillPriority;

	struct FReplay
	{
		FDreamSkillAction Action;
		FDreamSkillArbitration Frame;
		FDreamSkillInput Input;
		TArray<FDreamSkillRoute> Routes;

		FReplay()
		{
			Action.Id = TEXT("A1");
			Action.DurationMs = 850;
			Window(TEXT("Chain"), TEXT("combo"), 420, 620);
			Window(TEXT("Evade"), TEXT("cancel"), 520, 800);
			Frame.State = TEXT("Sword.A1");
			Frame.Action = &Action;
			Frame.Current = {FGuid::NewGuid(), FGuid::NewGuid(), Action.Id, 4, 2};
			Frame.Started = 1000;
			Frame.Previous = 1500;
			Frame.Now = 1540;
			Input.Reset(180);
		}

		void Window(FName Name, FName Kind, int32 Start, int32 End)
		{
			auto& Item = Action.Windows.AddDefaulted_GetRef();
			Item.Id = Name;
			Item.Kind = Kind;
			Item.StartMs = Start;
			Item.EndMs = End;
		}

		int32 Add(FName Id, FName Trigger, FName Target, FName WindowName = NAME_None, EPriority Priority = EPriority::Normal)
		{
			auto& Route = Routes.AddDefaulted_GetRef();
			Route.From = Frame.State;
			Route.Edge.Id = Id;
			Route.Edge.Trigger = Trigger;
			Route.Edge.Target = Target;
			Route.Edge.Window = WindowName;
			Route.Edge.Priority = Priority;
			return Routes.Num() - 1;
		}

		uint64 Push(FName Trigger) { return Input.Push(Trigger, Frame.Now, Frame.Current); }
		FDreamSkillChoice Pick() const { return Frame.Choose(Routes, Input); }
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskAnimationWindows, "DreamSkill.Animation.Clock.WindowMapping",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskAnimationWindows::RunTest(const FString& Parameters)
	{
		FReplay R;
		R.Add(TEXT("Next"), TEXT("Input.Light"), TEXT("Sword.A2"), TEXT("Chain"));
		R.Frame.Previous = 1700;
		R.Frame.Now = 1800;
		R.Frame.PreviousLocalMs = 350;
		R.Frame.LocalMs = 400;
		const auto Id = R.Push(TEXT("Input.Light"));
		TestEqual(TEXT("Half-speed master has not opened Chain"), R.Pick().Index, INDEX_NONE);
		R.Frame.Previous = R.Frame.Now;
		R.Frame.Now = 2300;
		R.Frame.PreviousLocalMs = 400;
		R.Frame.LocalMs = 650;
		TestEqual(TEXT("Long frame crosses open at 1840 before expiry at 1980"), R.Pick().CommandId, Id);
		R.Input.Tried(Id);
		TestEqual(TEXT("Retry cannot reuse the earlier crossing"), R.Pick().Index, INDEX_NONE);
		R.Frame.Previous = R.Frame.Now = 2400;
		R.Frame.PreviousLocalMs = R.Frame.LocalMs = 500;
		const auto Paused = R.Push(TEXT("Input.Light"));
		TestEqual(TEXT("Stationary sample within window"), R.Pick().CommandId, Paused);
		R.Frame.LocalMs = R.Frame.PreviousLocalMs = 620;
		TestEqual(TEXT("Right endpoint remains exclusive"), R.Pick().Index, INDEX_NONE);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskArbitrationPriority, "DreamSkill.Runtime.Arbitration.Priority",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskArbitrationPriority::RunTest(const FString& Parameters)
	{
		FReplay R;
		const int32 Next = R.Add(TEXT("Next"), TEXT("Input.Light"), TEXT("Sword.A2"), TEXT("Chain"));
		const int32 Branch = R.Add(TEXT("Branch"), TEXT("Input.Heavy"), TEXT("Frost.Slash"), TEXT("Chain"));
		const int32 Escape = R.Add(TEXT("Escape"), TEXT("Input.Dodge"), TEXT("Dodge.Step"), TEXT("Evade"), EPriority::Low);
		const int32 Interrupt = R.Add(TEXT("Stagger"), TEXT("Combat.Stagger"), TEXT("Hit"));
		const int32 Death = R.Add(TEXT("Death"), TEXT("Combat.Death"), TEXT("Dead"));
		R.Add(TEXT("Finish"), TEXT("Completed"), TEXT("End"), NAME_None, EPriority::Critical);
		R.Frame.bCompleted = true;
		const uint64 Light = R.Push(TEXT("Input.Light"));
		const uint64 Heavy = R.Push(TEXT("Input.Heavy"));
		TestTrue(TEXT("Newest at equal rank beats completion"), Heavy > Light && R.Pick().Index == Branch && R.Pick().CommandId == Heavy);
		R.Routes[Next].Edge.Priority = EPriority::Medium;
		TestTrue(TEXT("Authored priority outranks arrival"), R.Pick().Index == Next && R.Pick().CommandId == Light);
		R.Routes[Next].Edge.Priority = EPriority::Critical;
		const uint64 Evade = R.Push(TEXT("Input.Dodge"));
		TestTrue(TEXT("Explicit cancel beats critical branch"), R.Pick().Index == Escape && R.Pick().CommandId == Evade);
		R.Frame.bPending = true;
		TestTrue(TEXT("Pending blocks ordinary branches, explicit cancel and completion"), R.Pick().Candidates == 0);
		const uint64 Stagger = R.Push(TEXT("Combat.Stagger"));
		TestTrue(TEXT("Forced interruption survives pending"), R.Pick().Index == Interrupt && R.Pick().CommandId == Stagger);
		const uint64 Dead = R.Push(TEXT("Combat.Death"));
		TestTrue(TEXT("Death preempts interruption"), R.Pick().Index == Death && R.Pick().Candidates == 2);
		R.Frame.bPending = false;
		const FDreamSkillChoice All = R.Pick();
		TestTrue(TEXT("All six eligible, one winner, no input consumed"),
			All.Index == Death && All.CommandId == Dead && All.Candidates == 6 && R.Input.Commands().Num() == 5);
		R.Routes.Swap(Next, Death);
		TestTrue(TEXT("Reordering does not change winner"), R.Pick().Index == Next && R.Pick().CommandId == Dead);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskArbitrationWindows, "DreamSkill.Runtime.Arbitration.Windows",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskArbitrationWindows::RunTest(const FString& Parameters)
	{
		FReplay R;
		const int32 First = R.Add(TEXT("First"), TEXT("Input.Light"), TEXT("Sword.A2"), TEXT("Chain"));
		R.Frame.Previous = 1300;
		R.Frame.Now = 1700;
		R.Input.Push(TEXT("Input.Light"), 1240, R.Frame.Current);
		TestTrue(TEXT("Expiry exactly at opening"), R.Pick().Index == INDEX_NONE);
		const uint64 Crossed = R.Input.Push(TEXT("Input.Light"), 1300, R.Frame.Current);
		TestTrue(TEXT("First inspection can cross an entire window"), R.Pick().Index == First && R.Pick().CommandId == Crossed);
		R.Input.Tried(Crossed);
		TestTrue(TEXT("Rejected retries cannot reuse a past intersection"), R.Pick().Index == INDEX_NONE);
		R.Input.Push(TEXT("Input.Light"), 1620, R.Frame.Current);
		TestTrue(TEXT("Closing millisecond is excluded"), R.Pick().Index == INDEX_NONE);

		R.Input.Clear();
		R.Input.Push(TEXT("Input.Light"), 1450, R.Frame.Current);
		R.Window(TEXT("Late"), TEXT("combo"), 619, 700);
		const int32 Second = R.Add(TEXT("Second"), TEXT("Input.Light"), TEXT("Sword.A3"), TEXT("Late"));
		const auto Ambiguous = R.Pick();
		TestTrue(TEXT("One ms of overlap at equal rank rejects the choice"),
			Ambiguous.Candidates == 2 && Ambiguous.Index == INDEX_NONE && Ambiguous.CommandId == 0);
		R.Action.Windows.Last().StartMs = 620;
		R.Routes.Swap(First, Second);
		TestTrue(TEXT("First of two adjacent windows wins across a long frame"), R.Pick().Index == Second && R.Pick().Candidates == 2);
		R.Routes[Second].Edge.Window = TEXT("Missing");
		R.Action.Windows.Last().EndMs = 900;
		TestTrue(TEXT("Missing and out-of-action windows are ineligible"), R.Pick().Candidates == 0);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskArbitrationRelease, "DreamSkill.Runtime.Arbitration.Release",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskArbitrationRelease::RunTest(const FString& Parameters)
	{
		for (bool bHold : {false, true})
		{
			FReplay R;
			R.Action.Id = bHold ? TEXT("Hold") : TEXT("Draw");
			R.Action.DurationMs = bHold ? 1200 : 300;
			R.Frame.State = bHold ? TEXT("Bow.Hold") : TEXT("Bow.Draw");
			R.Frame.Current.ActionId = R.Action.Id;
			R.Frame.Now = R.Frame.Started + R.Action.DurationMs;
			R.Frame.Previous = R.Frame.Now - 16;
			R.Frame.bCompleted = true;
			const int32 Finish = R.Add(TEXT("Full"), TEXT("Completed"), TEXT("Bow.Release"), NAME_None, EPriority::Critical);
			const int32 Release = R.Add(bHold ? TEXT("Loose") : TEXT("Early"), TEXT("Input.Bow.Released"),
				bHold ? TEXT("Bow.Release") : TEXT("Bow.Lower"), NAME_None, EPriority::Low);
			R.Input.Push(TEXT("Input.Bow"), 900, {});
			R.Input.EndRound(1000, R.Frame.Current);
			TestTrue(TEXT("Completion has no input ID"), R.Pick().Index == Finish && R.Pick().CommandId == 0);
			const uint64 Id = R.Push(TEXT("Input.Bow.Released"));
			const FDreamSkillChoice Winner = R.Pick();
			TestTrue(TEXT("Release on completion frame wins exactly once"), Id && Winner.Index == Release
				&& Winner.CommandId == Id && Winner.Candidates == 2 && R.Input.Consume(Id) && !R.Input.Consume(Id));
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskArbitrationGuards, "DreamSkill.Runtime.Arbitration.Guards",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskArbitrationGuards::RunTest(const FString& Parameters)
	{
		FReplay R;
		const int32 Granted = R.Add(TEXT("Punish"), TEXT("Input.Light"), TEXT("Sword.Counter"), TEXT("Chain"));
		const int32 Ordinary = R.Add(TEXT("Next"), TEXT("Input.Light"), TEXT("Sword.A2"), TEXT("Chain"));
		R.Routes[Granted].Edge.Guard = TEXT("HasGrant(Perfect)");
		R.Routes[Ordinary].Edge.Guard = TEXT("! (HasGrant(Perfect))");
		R.Push(TEXT("Input.Light"));
		TestTrue(TEXT("Complementary guards leave a single branch"), R.Pick().Index == Ordinary && R.Pick().Candidates == 1);
		R.Frame.Grants.Add(TEXT("Perfect"));
		TestTrue(TEXT("Grant belongs to this action"), R.Pick().Index == Granted && R.Pick().Candidates == 1);
		R.Routes.SetNum(1);
		R.Routes[0].Edge.Guard = TEXT("!HasTag( Self, State.PhaseTwo )");
		TestTrue(TEXT("Missing tag provider is not proof of absence"), R.Pick().Candidates == 0);
		R.Frame.HasTag = [](FName Tag) { return Tag == TEXT("State.PhaseTwo"); };
		TestTrue(TEXT("A matching tag blocks the negative guard"), R.Pick().Candidates == 0);
		R.Frame.HasTag = [](FName) { return false; };
		TestTrue(TEXT("Confirmed absence enables the negative guard"), R.Pick().Index == Granted);
		R.Routes[0].Edge.Guard = TEXT("CanSpend(20)");
		TestTrue(TEXT("Unregistered guard is ineligible"), R.Pick().Candidates == 0);
		R.Frame.Evaluate = [](const FString& Text) { return Text == TEXT("CanSpend(20)"); };
		TestTrue(TEXT("Forward the complete guard to the project"), R.Pick().Index == Granted);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskArbitrationSource, "DreamSkill.Runtime.Arbitration.Source",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskArbitrationSource::RunTest(const FString& Parameters)
	{
		FReplay R;
		R.Add(TEXT("Next"), TEXT("Input.Light"), TEXT("Sword.A2"), TEXT("Chain"));
		for (int32 I = 0; I < 4; ++I)
		{
			auto Stale = R.Frame.Current;
			if (I == 0) --Stale.Generation;
			if (I == 1) --Stale.Version;
			if (I == 2) Stale.Owner = FGuid::NewGuid();
			if (I == 3) Stale.ExecutionId = FGuid::NewGuid();
			R.Input.Push(TEXT("Input.Light"), R.Frame.Now, Stale);
		}
		TestTrue(TEXT("Reject stale generations, versions, owners and casts"), R.Pick().Candidates == 0);
		R.Push(TEXT("Input.Light"));
		R.Routes[0].From = TEXT("Sword.A2");
		TestTrue(TEXT("Must originate in this state"), R.Pick().Candidates == 0);
		R.Frame.State = TEXT("Sword.A2");
		TestTrue(TEXT("Window owner must match the qualified state"), R.Pick().Candidates == 0);
		R.Frame.State = R.Routes[0].From = TEXT("Sword.A1");
		R.Frame.Now = MAX_int64 - 5;
		R.Frame.Previous = R.Frame.Started = MAX_int64 - 10;
		R.Push(TEXT("Input.Light"));
		TestTrue(TEXT("Reject overflowing absolute windows"), R.Pick().Candidates == 0);

		R.Frame = {};
		R.Routes.Reset();
		R.Input.Clear();
		R.Frame.State = TEXT("Idle");
		R.Add(TEXT("Start"), TEXT("Input.Light"), TEXT("Sword.A1"));
		const uint64 IdleCommand = R.Push(TEXT("Input.Light"));
		TestTrue(TEXT("Idle input needs no active execution"), R.Pick().Index == 0 && R.Pick().CommandId == IdleCommand);
		R.Frame.State = TEXT("Hit");
		const int32 Rejoin = R.Add(TEXT("Rejoin"), TEXT("Completed"), TEXT("Idle"));
		const uint64 Signal = R.Push(TEXT("Completed"));
		TestTrue(TEXT("Hit recovery accepts explicit completion"), R.Pick().Index == Rejoin && R.Pick().CommandId == Signal);
		R.Frame.State = TEXT("Dead");
		R.Add(TEXT("Invalid"), TEXT("Input.Light"), TEXT("Sword.A1"));
		TestTrue(TEXT("Death is terminal"), R.Pick().Candidates == 0);
		return !HasAnyErrors();
	}
}
#endif
