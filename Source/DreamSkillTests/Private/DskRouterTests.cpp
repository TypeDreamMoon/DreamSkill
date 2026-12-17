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
}
#endif
