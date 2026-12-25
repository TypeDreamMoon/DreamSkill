// Copyright DreamMoon. All Rights Reserved.

#include "DskSoakRoutes.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && DSK_WITH_TREE

#include "DreamSkillComponent.h"
#include "DreamSkillRouter.h"
#include "DreamSkillSimulation.h"
#include "DskHostTests.h"
#include "DskTestWorld.h"
#include "DskTreeCompiler.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Tests::Soak
{
	bool FRevision::Build(int32 Version, FString& Error)
	{
		Set.Reset(NewObject<UDreamSkillSet>());
		Set->SetId = TEXT("Rehearsal");
		Set->SourceFile = TEXT("Rehearsal.dsks");
		Set->Version = Version;
		Set->Fingerprint = FGuid(1, 2, 3, Version).ToString(EGuidFormats::Digits);
		Set->Backend = TEXT("AsyncTest");
		Set->Inputs.Add(TEXT("IA_Attack"), TEXT("Input.Attack"));
		Set->InputBufferMs = 140;
		auto* Skill = NewObject<UDreamSkillAsset>(Set.Get());
		Set->Skills.Add(TEXT("Edge"), Skill);
		auto& Def = Skill->Definition;
		Def.SkillId = TEXT("Edge");
		Def.Ability = TEXT("AsyncAbility");
		Def.Entry = TEXT("First");
		Def.Version = Version;
		for (FName Name : { FName(TEXT("First")), FName(TEXT("Second")) })
		{
			auto& Action = Def.Actions.AddDefaulted_GetRef();
			Action.Id = Name;
			Action.DurationMs = 200;
			Action.Markers.Add(TEXT("Impact"), 40);
			Action.StableId = FGuid(1, 1, 1, Def.Actions.Num());
		}
		auto& Gate = Def.Actions[0].Windows.AddDefaulted_GetRef();
		Gate.Kind = TEXT("combo");
		Gate.Id = TEXT("Chain");
		Gate.StartMs = Version == 1 ? 80 : 120;
		Gate.EndMs = 180;
		auto Add = [&](FName From, FName Name, FName Trigger, FName To, FName Window = NAME_None)
		{
			auto& Route = Set->Routes.AddDefaulted_GetRef();
			Route.StableId = FGuid(2, 2, 2, Set->Routes.Num());
			Route.From = From;
			Route.Edge.Id = Name;
			Route.Edge.Trigger = Trigger;
			Route.Edge.Target = To;
			Route.Edge.Window = Window;
			Route.Edge.SourceLine = Set->Routes.Num();
			Route.Edge.SourceFile = TEXT("Rehearsal.dtr");
		};
		Add(TEXT("Idle"), TEXT("Start"), TEXT("Input.Attack"), TEXT("Edge.First"));
		Add(TEXT("Edge.First"), TEXT("Link"), TEXT("Input.Attack"), TEXT("Edge.Second"), TEXT("Chain"));
		Add(TEXT("Edge.First"), TEXT("Death"), TEXT("Combat.Death"), TEXT("Dead"));
		Add(TEXT("Edge.First"), TEXT("Stagger"), TEXT("Combat.Stagger"), TEXT("Hit"));
		Add(TEXT("Edge.First"), TEXT("Stop"), TEXT("Completed"), TEXT("End"));
		Add(TEXT("Edge.Second"), TEXT("Stop"), TEXT("Completed"), TEXT("End"));
		Add(TEXT("Hit"), TEXT("Rejoin"), TEXT("Completed"), TEXT("Idle"));
		UStateTree* Fresh = nullptr;
		TArray<Compiler::FIssue> Issues;
		if (!Set->Validate(Error)) { return false; }
		if (!Compiler::BuildSkillTree(*Set, {}, false, Fresh, Issues) || !Fresh || !Fresh->IsReadyToRun())
		{
			Error = Issues.IsEmpty() ? FString(TEXT("No compiled native route graph.")) : Issues[0].Diagnostic.Message;
			return false;
		}
		Tree.Reset(Fresh);
		return true;
	}

	bool FRoutes::Prepare(FString& Error)
	{
		if (!Before.Build(1, Error) || !After.Build(2, Error)) { return false; }
		TArray<FDreamSkillSimStep> Steps;
		for (const int32 At : { 0, 70, 80, 120, 280, 320 })
		{
			auto& Step = Steps.AddDefaulted_GetRef();
			Step.Now = At;
			if (At == 0 || At == 70) { Step.Commands.Add(TEXT("IA_Attack")); }
		}
		TArray<FDreamSkillSimFrame> Original, Changed, Repeated;
		if (!FDreamSkillSimulation::Replay(*Before.Set, Steps, Original, Error) ||
			!FDreamSkillSimulation::Replay(*After.Set, Steps, Changed, Error) ||
			!FDreamSkillSimulation::Replay(*Before.Set, Steps, Repeated, Error)) { return false; }
		if (FDreamSkillSimulation::FirstDifference(Original, Repeated, Error) != INDEX_NONE) { return false; }
		FString Diff;
		Divergence = FDreamSkillSimulation::FirstDifference(Original, Changed, Diff);
		if (Divergence != 2 || Original[2].State != TEXT("Edge.Second") || Changed[2].State != TEXT("Edge.First")
			|| Changed[3].State != TEXT("Edge.Second"))
		{
			Error = TEXT("Expected a version mismatch at the 80 ms window: ") + Diff;
			return false;
		}
		return true;
	}

	bool FRoutes::Play(UDreamSkillComponent& Host, UDreamSkillRouter& Router, UDskAsyncTestBackend& Backend,
		FCounts& Counts, FString& Error) const
	{
		Error.Reset();
		if (!Host.Equip(Before.Set.Get(), &Backend, Error)) { return false; }
		++Counts.Equips;
		ON_SCOPE_EXIT { Router.Shutdown(); Host.Unequip(); Backend.bPending = false; };
		if (!Router.Start(&Host, Before.Set.Get(), Before.Tree.Get(), Error)) { return false; }
		auto At = [&](int32 Ms, FName Expected, FName Input = NAME_None)
		{
			if ((!Input.IsNone() && !Router.Push(Input, Ms)) || !Router.Step(Ms)
				|| Router.State() != Expected || Router.Observed() != Expected)
			{
				Error = FString::Printf(TEXT("Expected %s at %d ms, got %s/%s. %s"), *Expected.ToString(), Ms,
					*Router.State().ToString(), *Router.Observed().ToString(), *Router.LastError());
				return false;
			}
			return true;
		};
		if (!At(0, TEXT("Edge.First"), TEXT("IA_Attack"))) { return false; }
		const auto Prior = Host.Current();
		switch (Counts.Rounds % 3)
		{
		case 0:
		{
			FString Refusal;
			if (Host.QueueRevision(*After.Set, Before.Tree.Get(), Refusal) || Refusal.IsEmpty() || Host.HasQueuedRevision())
			{
				Error = TEXT("A mismatched StateTree must not occupy the revision queue.");
				return false;
			}
			++Counts.MismatchedTrees;
			if (!Host.QueueRevision(*After.Set, After.Tree.Get(), Error)) { return false; }
			if (!At(70, TEXT("Edge.First"), TEXT("IA_Attack")) || !At(80, TEXT("Edge.Second"))) { return false; }
			if (Host.Current().Version != 1 || !Host.HasQueuedRevision() || !Host.IsActiveSkill() ||
				Host.Stop(Prior) || Router.ConsumedInputs() != 2)
			{
				Error = TEXT("The current cast lost its original version or accepted a stale handle.");
				return false;
			}
			++Counts.StaleHandles;
			if (!At(280, TEXT("Idle"))) { return false; }
			if (Host.Revision() != 2 || Host.HasQueuedRevision() || Host.Fingerprint() != After.Set->Fingerprint ||
				Host.QueueRevision(*Before.Set, Before.Tree.Get(), Refusal))
			{
				Error = TEXT("The host failed to install the compatible revision exactly once at idle.");
				return false;
			}
			if (!At(300, TEXT("Edge.First"), TEXT("IA_Attack")) || !At(370, TEXT("Edge.First"), TEXT("IA_Attack"))
				|| !At(380, TEXT("Edge.First")) || !At(420, TEXT("Edge.Second")) || !At(620, TEXT("Idle"))) { return false; }
			if (Host.IsActiveSkill() || !Backend.Live.IsEmpty() || Router.ConsumedInputs() != 4)
			{
				Error = TEXT("Version handoff left a live handle or replayed input.");
				return false;
			}
			Counts.Branches += 2;
			++Counts.Revisions;
			break;
		}
		case 1:
		{
			Backend.bPending = true;
			if (!At(90, TEXT("Edge.First"), TEXT("IA_Attack"))) { return false; }
			if (!Host.HasPending()) { Error = TEXT("Expected the backend to reserve a branch before death."); return false; }
			const auto Ticket = Backend.Last;
			if (!Router.Push(TEXT("Combat.Stagger"), 100)) { Error = TEXT("Stagger was not queued."); return false; }
			if (!At(100, TEXT("Dead"), TEXT("Combat.Death"))) { return false; }
			Backend.Resolve(Ticket, EDreamSkillResult::CommittedRunning);
			if (!At(110, TEXT("Dead"))) { return false; }
			if (!Backend.Aborts.Contains(Ticket.RequestId) || Host.IsActiveSkill() || Host.HasPending() ||
				!Backend.Live.IsEmpty() || Router.ConsumedInputs() != 1 || Router.Push(TEXT("IA_Attack"), 120))
			{
				Error = TEXT("Death allowed an aborted branch to resume or left its backend live.");
				return false;
			}
			++Counts.Deaths;
			++Counts.LateResults;
			break;
		}
		default:
			if (!At(20, TEXT("Hit"), TEXT("Combat.Stagger")) || !At(100, TEXT("Idle"), TEXT("Completed"))) { return false; }
			if (Host.IsRecovering() || Host.IsActiveSkill() || !Backend.Live.IsEmpty())
			{
				Error = TEXT("Hit recovery retained an active handle.");
				return false;
			}
			++Counts.Interruptions;
			break;
		}
		++Counts.Rounds;
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskSoakRevisionBoundary, "DreamSkill.Stability.RoutedRevision",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskSoakRevisionBoundary::RunTest(const FString&)
	{
		FRoutes Routes;
		FString Error;
		if (!Routes.Prepare(Error)) { AddError(Error); return false; }
		FDskTestWorld World;
		if (!World.Open(*this)) { return false; }
		auto* Host = NewObject<UDreamSkillComponent>(World.Fighter);
		auto* Router = NewObject<UDreamSkillRouter>(World.Fighter);
		auto* Backend = NewObject<UDskAsyncTestBackend>(Host);
		Host->RegisterComponent();
		Router->RegisterComponent();
		FCounts Counts;
		for (int32 Round = 0; Round < 6; ++Round)
		{
			if (!Routes.Play(*Host, *Router, *Backend, Counts, Error))
			{
				AddError(FString::Printf(TEXT("Route round %d: %s"), Round, *Error));
				return false;
			}
		}
		TestTrue(TEXT("Two rounds each of death, recovery and versioned combat"), Counts.Deaths == 2 &&
			Counts.Interruptions == 2 && Counts.Revisions == 2 && Counts.StaleHandles == 2 && Counts.Branches == 4);
		return !HasAnyErrors();
	}
}

#endif
