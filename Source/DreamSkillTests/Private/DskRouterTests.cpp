// Copyright DreamMoon. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && DSK_WITH_TREE

#include "DreamSkillComponent.h"
#include "DreamSkillRouter.h"
#include "DskGasFixture.h"
#include "DskHostTests.h"
#include "DskTreeCompiler.h"
#include "Misc/AutomationTest.h"
#include "StateTree.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Tests::Routing
{
	using EResult = EDreamSkillResult;

	/** Real native preview graph and host. Only the adapter's commit schedule is simulated. */
	struct FSession
	{
		FAutomationTestBase& Test;
		FDskGasFixture World;
		TStrongObjectPtr<UDreamSkillSet> Set;
		TStrongObjectPtr<UStateTree> Tree;
		UDreamSkillComponent* Host = nullptr;
		UDreamSkillRouter* Router = nullptr;
		UDskAsyncTestBackend* Backend = nullptr;

		explicit FSession(FAutomationTestBase& InTest) : Test(InTest) {}
		~FSession()
		{
			if (Router) Router->Shutdown();
			if (Host) Host->Unequip();
		}

		FDreamSkillDefinition& Skill(FName Slot, FName Entry, FName Other)
		{
			auto* Asset = NewObject<UDreamSkillAsset>(Set.Get());
			Set->Skills.Add(Slot, Asset);
			FDreamSkillDefinition& Def = Asset->Definition;
			Def.SkillId = Slot;
			Def.Ability = TEXT("AsyncAbility");
			Def.Entry = Entry;
			for (FName Name : {Entry, Other})
			{
				auto& Action = Def.Actions.AddDefaulted_GetRef();
				Action.Id = Name;
				Action.DurationMs = 850;
				Action.StableId = FGuid::NewGuid();
			}
			return Def;
		}

		void Route(FName From, FName Edge, FName Trigger, FName Target, FName Window = NAME_None)
		{
			auto& Row = Set->Routes.AddDefaulted_GetRef();
			Row.From = From;
			Row.StableId = FGuid::NewGuid();
			Row.Edge.Id = Edge;
			Row.Edge.Trigger = Trigger;
			Row.Edge.Target = Target;
			Row.Edge.Window = Window;
			Row.Edge.SourceFile = TEXT("RouterFixture.dtr");
			Row.Edge.SourceLine = Set->Routes.Num();
		}

		bool Preview(TStrongObjectPtr<UStateTree>& Out)
		{
			TArray<Compiler::FIssue> Issues;
			UStateTree* PreviewTree = nullptr;
			if (!Compiler::BuildSkillTree(*Set, {}, false, PreviewTree, Issues))
			{
				for (const auto& Issue : Issues) Test.AddError(Issue.Diagnostic.Code + TEXT(" ") + Issue.Diagnostic.Message);
				return false;
			}
			Out.Reset(PreviewTree);
			return Test.TestTrue(TEXT("Compiled, runnable preview"), Out.IsValid() && Out->IsReadyToRun());
		}

		bool Open(bool bStart = true)
		{
			if (!World.Open(Test)) return false;
			Host = NewObject<UDreamSkillComponent>(World.Fighter);
			Host->RegisterComponent();
			Router = NewObject<UDreamSkillRouter>(World.Fighter);
			Router->RegisterComponent();
			Backend = NewObject<UDskAsyncTestBackend>(Host);
			Set.Reset(NewObject<UDreamSkillSet>());
			Set->SetId = TEXT("RouterFixture");
			Set->Fingerprint = FGuid::NewGuid().ToString(EGuidFormats::Digits);
			Set->Backend = Backend->Kind();
			Set->Inputs.Add(TEXT("IA_Light"), TEXT("Input.Light"));
			Set->Inputs.Add(TEXT("IA_Heavy"), TEXT("Input.Heavy"));
			Set->InputBufferMs = 180;
			auto& Sword = Skill(TEXT("Sword"), TEXT("A1"), TEXT("A2"));
			auto& Window = Sword.Actions[0].Windows.AddDefaulted_GetRef();
			Window.Id = TEXT("Chain");
			Window.Kind = TEXT("combo");
			Window.StartMs = 420;
			Window.EndMs = 620;
			// Branch explicitly targets a different action from Frost's default entry.
			Skill(TEXT("Frost"), TEXT("Windup"), TEXT("Slash"));
			Route(TEXT("Idle"), TEXT("Light"), TEXT("Input.Light"), TEXT("Sword.A1"));
			Route(TEXT("Sword.A1"), TEXT("Next"), TEXT("Input.Light"), TEXT("Sword.A2"), TEXT("Chain"));
			Route(TEXT("Sword.A1"), TEXT("Branch"), TEXT("Input.Heavy"), TEXT("Frost.Slash"), TEXT("Chain"));
			Route(TEXT("Sword.A1"), TEXT("Death"), TEXT("Combat.Death"), TEXT("Dead"));
			Route(TEXT("Sword.A1"), TEXT("Stagger"), TEXT("Combat.Stagger"), TEXT("Hit"));
			Route(TEXT("Hit"), TEXT("Rejoin"), TEXT("Completed"), TEXT("Idle"));
			Route(TEXT("Sword.A2"), TEXT("Finish"), TEXT("Completed"), TEXT("End"));
			if (!Preview(Tree)) return false;
			FString Error;
			if (!Host->Equip(Set.Get(), Backend, Error)) { Test.AddError(Error); return false; }
			if (!bStart) return true;
			if (!Router->Start(Host, Set.Get(), Tree.Get(), Error)) { Test.AddError(Error); return false; }
			return At(TEXT("Idle"));
		}

		bool At(FName Expected)
		{
			const FName Leaf(*(TEXT("Observe_") + Expected.ToString().Replace(TEXT("."), TEXT("_"))));
			return Test.TestTrue(FString::Printf(TEXT("Expected %s, host=%s observed=%s native leaf=%s"),
				*Expected.ToString(), *Router->State().ToString(), *Router->Observed().ToString(), *Router->Leaf().ToString()),
				Router->State() == Expected && Router->Observed() == Expected && Router->Leaf() == Leaf);
		}

		bool Step(int64 Now, FName Expected)
		{
			if (!Router->Step(Now))
			{
				Test.AddError(FString::Printf(TEXT("Route step at %lld ms: %s"), Now, *Router->LastError()));
				return false;
			}
			return At(Expected);
		}

		bool Begin()
		{
			if (!Open()) return false;
			const uint64 Light = Router->Push(TEXT("IA_Light"), 0);
			return Step(0, TEXT("Sword.A1")) && Test.TestTrue(TEXT("One mapped press, one native activation"),
				Light && Host->ActiveSlot() == TEXT("Sword") && Host->Current().ActionId == TEXT("A1")
				&& Router->Consumed() == 1 && Backend->RequestCount == 1 && Router->Trace().Num() == 1
				&& Router->Trace()[0].CommandId == Light && Router->Trace()[0].bConsumed);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskRouterSuccess, "DreamSkill.Runtime.Router.Success",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskRouterSuccess::RunTest(const FString& Parameters)
	{
		FSession S(*this);
		if (!S.Begin()) return false;
		const auto A1 = S.Host->Current();
		const uint64 Light = S.Router->Push(TEXT("IA_Light"), 300);
		if (!S.Step(419, TEXT("Sword.A1")) || !S.Step(420, TEXT("Sword.A2"))) return false;
		const auto A2 = S.Host->Current();
		TestTrue(TEXT("Same cast, exactly one new generation"), Light && A1.ExecutionId == A2.ExecutionId
			&& A2.Generation == A1.Generation + 1 && A2.ActionId == TEXT("A2") && S.Backend->Last.bInternal
			&& S.Router->Consumed() == 2 && S.Router->Trace().Last().CommandId == Light);
		S.Backend->EndExternally(A1, true);
		if (!S.Step(420, TEXT("Sword.A2")) || !S.Step(1269, TEXT("Sword.A2")) || !S.Step(1270, TEXT("Idle"))) return false;
		TestTrue(TEXT("Completion without replay or extra consumption"), !S.Host->IsActiveSkill() && S.Backend->RequestCount == 2
			&& S.Router->Consumed() == 2 && S.Router->Trace().Last().CommandId == 0 && S.Router->Trace().Last().Edge == TEXT("Finish"));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskRouterRetry, "DreamSkill.Runtime.Router.RejectedRetry",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskRouterRetry::RunTest(const FString& Parameters)
	{
		FSession S(*this);
		if (!S.Begin()) return false;
		const auto Source = S.Host->Current();
		S.Backend->Denial = TEXT("NoStamina");
		const uint64 Heavy = S.Router->Push(TEXT("IA_Heavy"), 300);
		if (!S.Step(420, TEXT("Sword.A1"))) return false;
		const auto Rejected = S.Router->Trace().Last();
		TestTrue(TEXT("Rejection preserves the source and command"), Rejected.Result == EResult::RejectedAlive
			&& Rejected.Reason == TEXT("NoStamina") && Rejected.CommandId == Heavy && !Rejected.bConsumed
			&& S.Host->Current() == Source && S.Host->Snapshot().LocalMs == 420 && S.Backend->IsLive(Source));
		S.Backend->Denial = NAME_None;
		if (!S.Step(450, TEXT("Frost.Slash"))) return false;
		const auto& Won = S.Router->Trace().Last();
		TestTrue(TEXT("Same buffered input takes the explicit target only after commit"),
			Won.CommandId == Heavy && Won.bConsumed && Won.InputAt == 300 && Won.Now == 450
			&& Won.RouteId == Rejected.RouteId && S.Host->Current().ActionId == TEXT("Slash") && S.Router->Consumed() == 2
			&& S.Host->Current().ExecutionId != Source.ExecutionId && S.Backend->Stops.Contains(Source) && S.Backend->RequestCount == 2);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskRouterDelayed, "DreamSkill.Runtime.Router.Delayed",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskRouterDelayed::RunTest(const FString& Parameters)
	{
		FSession S(*this);
		if (!S.Begin()) return false;
		const auto Sword = S.Host->Current();
		S.Backend->bPending = true;
		const uint64 Heavy = S.Router->Push(TEXT("IA_Heavy"), 300);
		if (!S.Step(420, TEXT("Sword.A1"))) return false;
		const auto Ticket = S.Backend->Last;
		const auto Pending = S.Router->Trace().Last();
		if (!TestTrue(TEXT("Hold the command without stopping its owner"), S.Host->HasPending()
			&& Pending.CommandId == Heavy && Pending.RequestId == Ticket.RequestId && Pending.Result == EResult::Pending
			&& !Pending.bConsumed && S.Host->Current() == Sword && S.Backend->IsLive(Sword))) return false;
		if (!S.Step(600, TEXT("Sword.A1"))) return false;
		TestTrue(TEXT("Reservation outlives the buffer without resubmitting"), S.Backend->RequestCount == 2
			&& S.Router->Consumed() == 1 && S.Router->Trace().Num() == 2);

		S.Backend->Resolve(Ticket, EResult::CommittedRunning);
		TestTrue(TEXT("Only the component switches in the backend callback"),
			S.Host->Current() == Ticket.Handle && S.Router->State() == TEXT("Sword.A1") && S.Router->Consumed() == 1);
		if (!S.Step(601, TEXT("Frost.Slash"))) return false;
		const auto Settled = S.Router->Trace().Last();
		TestTrue(TEXT("Resolve and consume exactly the reserved command"), Settled.RequestId == Ticket.RequestId
			&& Settled.CommandId == Heavy && Settled.bConsumed && Settled.Result == EResult::CommittedRunning
			&& Settled.Leaf == S.Router->Leaf() && S.Router->Consumed() == 2 && S.Backend->Stops.Contains(Sword));
		S.Backend->Resolve(Ticket, EResult::CommittedRunning);
		if (!S.Step(602, TEXT("Frost.Slash"))) return false;
		TestTrue(TEXT("Duplicate result produces no second handoff"), S.Router->Consumed() == 2 && S.Backend->RequestCount == 2
			&& S.Router->Trace().Num() == 3 && S.Backend->IsLive(Ticket.Handle) && S.Backend->Stops.Num() == 1);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskRouterTimeout, "DreamSkill.Runtime.Router.Timeout",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskRouterTimeout::RunTest(const FString& Parameters)
	{
		FSession S(*this);
		if (!S.Begin()) return false;
		const auto Sword = S.Host->Current();
		S.Host->TimeoutMs = 50;
		S.Backend->bPending = true;
		S.Router->Push(TEXT("Input.Heavy"), 300);
		if (!S.Step(420, TEXT("Sword.A1")) || !S.Step(469, TEXT("Sword.A1"))) return false;
		const auto Ticket = S.Backend->Last;
		if (!TestTrue(TEXT("Still reserved before the deadline"), S.Host->HasPending() && S.Backend->Aborts.IsEmpty())) return false;
		if (!S.Step(470, TEXT("Sword.A1"))) return false;
		const auto Timeout = S.Router->Trace().Last();
		TestTrue(TEXT("Exactly one timeout without consuming the branch"), !S.Host->HasPending()
			&& S.Backend->Aborts.Num() == 1 && S.Backend->Aborts[0] == Ticket.RequestId
			&& Timeout.RequestId == Ticket.RequestId && Timeout.Result == EResult::RejectedAlive && !Timeout.bConsumed);
		S.Backend->Resolve(Ticket, EResult::CommittedRunning);
		if (!S.Step(480, TEXT("Sword.A1"))) return false;
		TestTrue(TEXT("Discard late commit and do not retry an expired command"), !S.Backend->IsLive(Ticket.Handle)
			&& S.Backend->Stops.Contains(Ticket.Handle) && S.Host->Current() == Sword && S.Backend->IsLive(Sword)
			&& S.Backend->RequestCount == 2 && S.Router->Consumed() == 1 && S.Host->Snapshot().LocalMs == 480);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskRouterDeath, "DreamSkill.Runtime.Router.Death",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskRouterDeath::RunTest(const FString& Parameters)
	{
		FSession S(*this);
		if (!S.Begin()) return false;
		S.Backend->bPending = true;
		const uint64 Heavy = S.Router->Push(TEXT("IA_Heavy"), 420);
		if (!S.Step(420, TEXT("Sword.A1")) || !TestTrue(TEXT("Heavy branch reserved"), S.Host->HasPending())) return false;
		const auto Ticket = S.Backend->Last;
		S.Router->Push(TEXT("Combat.Stagger"), 430);
		S.Router->Push(TEXT("Combat.Death"), 430);
		if (!S.Step(430, TEXT("Dead"))) return false;
		const auto Death = S.Router->Trace().Last();
		TestTrue(TEXT("Death supersedes the pending branch and the forced hit"), Death.Edge == TEXT("Death")
			&& Death.CommandId != Heavy && Death.Candidates == 2 && S.Backend->Aborts.Contains(Ticket.RequestId)
			&& !S.Host->HasPending() && !S.Host->IsActiveSkill() && S.Router->ConsumedInputs() == 1);
		S.Backend->Resolve(Ticket, EResult::CommittedRunning);
		TestTrue(TEXT("Dead rejects inputs"), S.Router->Push(TEXT("IA_Light"), 440) == 0);
		if (!S.Step(440, TEXT("Dead"))) return false;
		TestTrue(TEXT("Late callback cannot revive or consume the abandoned command"), S.Backend->Live.IsEmpty()
			&& S.Backend->RequestCount == 2 && !S.Router->Trace().ContainsByPredicate([Heavy](const auto& Row)
			{
				return Row.CommandId == Heavy && Row.bConsumed;
			}));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskRouterExternalCancel, "DreamSkill.Runtime.Router.ExternalCancel",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskRouterExternalCancel::RunTest(const FString& Parameters)
	{
		FSession S(*this);
		if (!S.Begin()) return false;
		const auto Sword = S.Host->Current();
		S.Router->Push(TEXT("Input.Heavy"), 300);
		S.Backend->EndExternally(Sword, true);
		if (!S.Step(420, TEXT("Recover"))) return false;
		TestTrue(TEXT("Cancelled source cannot spend its queued branch"),
			S.Host->IsRecovering() && !S.Host->IsActiveSkill() && S.Backend->RequestCount == 1 && S.Router->Consumed() == 1);
		if (!S.Step(421, TEXT("Idle"))) return false;
		TestFalse(TEXT("Recovery completed"), S.Host->IsRecovering());
		S.Router->Push(TEXT("IA_Light"), 450);
		if (!S.Step(450, TEXT("Sword.A1"))) return false;
		const auto NewSword = S.Host->Current();
		S.Backend->EndExternally(Sword, true);
		if (!S.Step(451, TEXT("Sword.A1"))) return false;
		TestTrue(TEXT("Previous cast cannot stop its replacement"), S.Host->Current() == NewSword
			&& NewSword.ExecutionId != Sword.ExecutionId && S.Backend->IsLive(NewSword) && S.Router->Consumed() == 2);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskRouterOwnership, "DreamSkill.Runtime.Router.Ownership",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskRouterOwnership::RunTest(const FString& Parameters)
	{
		FSession S(*this);
		if (!S.Open(false)) return false;

		// Keep the equipped set and route layout identical. Only the other compiled
		// tree's embedded fingerprint differs when Start validates the association.
		const FString Fingerprint = S.Set->Fingerprint;
		S.Set->Fingerprint = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		TStrongObjectPtr<UStateTree> WrongTree;
		if (!S.Preview(WrongTree)) return false;
		S.Set->Fingerprint = Fingerprint;
		FString Error;
		TestTrue(TEXT("Wrong tree fingerprint rejected without acquiring the clock"),
			!S.Router->Start(S.Host, S.Set.Get(), WrongTree.Get(), Error) && !Error.IsEmpty()
			&& S.Router->Observed().IsNone() && S.Router->Push(TEXT("IA_Light"), 0) == 0);
		if (!S.Router->Start(S.Host, S.Set.Get(), S.Tree.Get(), Error)) { AddError(Error); return false; }
		if (!S.At(TEXT("Idle"))) return false;
		auto* Other = NewObject<UDreamSkillRouter>(S.World.Fighter);
		Other->RegisterComponent();
		TestFalse(TEXT("Reject a duplicate start"), S.Router->Start(S.Host, S.Set.Get(), S.Tree.Get(), Error));
		TestFalse(TEXT("Reject a competing router on the same host"), Other->Start(S.Host, S.Set.Get(), S.Tree.Get(), Error));
		if (!S.Step(5, TEXT("Idle"))) return false;

		S.Router->Shutdown();
		TestTrue(TEXT("Original router no longer owns the clock"), !S.Router->Step(6) && S.Router->Leaf().IsNone());
		if (!Other->Start(S.Host, S.Set.Get(), S.Tree.Get(), Error)) { AddError(Error); return false; }
		const uint64 InputId = Other->Push(TEXT("IA_Light"), 10);
		TestTrue(TEXT("The replacement alone can submit and consume"), InputId && Other->Step(10)
			&& Other->Observed() == TEXT("Sword.A1") && Other->Leaf() == TEXT("Observe_Sword_A1")
			&& Other->Consumed() == 1 && S.Backend->RequestCount == 1 && S.Router->Push(TEXT("IA_Light"), 10) == 0);
		Other->Shutdown();
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskRouterStagger, "DreamSkill.Runtime.Router.Stagger",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskRouterStagger::RunTest(const FString& Parameters)
	{
		FSession S(*this);
		if (!S.Begin()) return false;
		S.Router->Push(TEXT("Combat.Stagger"), 540);
		S.Router->Push(TEXT("IA_Heavy"), 540);
		if (!S.Step(540, TEXT("Hit"))) return false;
		TestTrue(TEXT("Stagger wins without consuming the heavy input"), S.Router->Trace().Last().Edge == TEXT("Stagger")
			&& S.Router->Trace().Last().Candidates == 2 && S.Router->ConsumedInputs() == 1 && S.Backend->RequestCount == 1);
		if (!S.Step(541, TEXT("Hit"))) return false;
		const uint64 Completed = S.Router->Push(TEXT("Completed"), 600);
		if (!S.Step(600, TEXT("Idle"))) return false;
		TestTrue(TEXT("Explicit hit completion returns to idle without counting a physical press"), Completed
			&& S.Router->Trace().Last().CommandId == Completed && S.Router->Trace().Last().Edge == TEXT("Rejoin")
			&& !S.Host->IsRecovering() && !S.Host->IsActiveSkill() && S.Router->ConsumedInputs() == 1 && S.Router->Consumed() == 3);
		return !HasAnyErrors();
	}
}
#endif
