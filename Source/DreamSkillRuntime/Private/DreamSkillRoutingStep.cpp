// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillRouter.h"
#include "DreamSkillProfiler.h"

#include "DreamSkillArbitration.h"
#include "DreamSkillComponent.h"
#include "DreamSkillCombatDriver.h"
#include "DreamSkillTreeBridge.h"
#include "Misc/ScopeExit.h"

bool UDreamSkillRouter::Step(int64 Now, const FDreamSkillContext& Context)
{
	if (!Skills || Skills->ClockOwner.Get() != this || bInStep || Skills->bBusy || Now < NowMs) { return false; }
	DSK_PROFILE_NAMED(Routing, Logical);
	bInStep = true;
	ON_SCOPE_EXIT
	{
		bInStep = false;
		if (bDeferredShutdown) { Shutdown(); }
		else if (Skills && Skills->HasQueuedRevision()) { Skills->TryInstallRevision(); }
	};
	const int64 Previous = NowMs;
#if WITH_EDITOR
	OnDebugStep.Broadcast(Now, Context);
#endif
	NowMs = Now;
	const bool bWasRecovering = Logical == TEXT("Recover");
	Skills->AdvancePending(int32(FMath::Min<int64>(Now - Previous, MAX_int32)));

	// Apply a delayed result only after the component leaves its mutation guard. Never
	// submit a second request for the reserved input, even if the decision is late.
	TOptional<FDreamSkillRouteTrace> Decision;
	if (Resolved && Waiting)
	{
		Decision = MoveTemp(Waiting);
		Waiting.Reset();
		const auto Reply = Resolved.GetValue();
		Resolved.Reset();
		Decision->Now = Now;
		FinishAttempt(WaitingIndex, *Decision, Reply, Context);
	}
	UpdateSource();

	FDreamSkillArbitration Frame;
	Frame.Previous = Previous;
	Frame.Now = Now;
	Frame.Started = Started;
	Frame.State = Logical;
	Frame.Current = Active;
	Frame.bPending = Skills->HasPending();
	Frame.Grants = Grants;
	Frame.HasTag = [&](FName Tag) { return Context.Tags.Contains(Tag) || Skills->Backend->HasTag(Tag); };
	Frame.Evaluate = Context.Evaluate;
	// Hold the exact definition through condition evaluation and the native callback.
	const auto Pinned = Skills->Active ? Skills->Active->GetDefinition() : nullptr;
	if (Pinned)
	{
		Frame.Action = Pinned->FindAction(Active.ActionId);
		const int32 Duration = Frame.Action->DurationMs;
		const int32 Local = int32(FMath::Min<int64>(Now - Started, Duration));
		if (Skills->bPlayingAnimation) { Frame.PreviousLocalMs = Skills->Active->GetLocalTimeMs(); }
		Skills->AdvanceClock(Active, Local);
		if (Skills->Current() != Active)
		{
			// Interrupted or replaced master. Retire the action before evaluating any stale inputs.
			UpdateSource();
			Frame.Current = Active;
			Frame.State = Logical;
			Frame.Action = nullptr;
			Frame.Grants.Reset();
		}
		else
		{
			Frame.LocalMs = Skills->Active->GetLocalTimeMs();
			Frame.bCompleted = Frame.LocalMs == Duration;
		}
	}

	if (IsValid(Skills->Combat()))
	{
		Frame.ImmuneToStagger = [&](double At) { return Skills->Combat()->ImmuneToStagger(At); };
	}
	// Evaluate the input at its timestamp, even when the same update crosses the unlock.
	if (Frame.Action)
	{
		Input.DiscardBlocked([&](const FDreamSkillCommand& Cmd)
		{
			const bool bBlocked = Cmd.Source == Active && Cmd.At >= Previous && Cmd.At <= Now &&
				Skills->Controls.IsBlocked(Skills->ActiveSlot(), Active.ActionId, int64(Frame.ActionTime(Cmd.At)), Cmd.Trigger);
#if WITH_EDITOR
			if (bBlocked) { Skills->OnDebugEvent.Broadcast(TEXT("Blocked"), Cmd.Trigger, TEXT("ControlLock")); }
#endif
			return bBlocked;
		});
	}
#if WITH_EDITOR
	if (OnDebugFilter.IsBound() && !Input.Commands().IsEmpty())
	{
		Frame.DebugFiltered = [&](const FDreamSkillRoute& Route, const TCHAR* Reason)
		{
			const auto& Edge = Route.Edge;
			for (const auto& Cmd : Input.Commands())
			{
				if (Cmd.Trigger != Edge.Trigger || Cmd.Source != Frame.Current || Cmd.At > Now) { continue; }
				const auto* Window = Frame.Action ? Frame.Action->FindWindow(Edge.Window) : nullptr;
				const int32 Local = Frame.LocalMs;
				FString Why = Reason;
				if (Window)
				{
					if (Local < Window->StartMs) { Why += FString::Printf(TEXT(" opens in %dms"), Window->StartMs - Local); }
					Why += FString::Printf(TEXT(" %s [%d,%d)ms"), *Edge.Window.ToString(), Window->StartMs, Window->EndMs);
				}
				OnDebugFilter.Broadcast(FString::Printf(TEXT("#%llu %s %s -> %s %s %s %s:%d"), Cmd.Id,
					*Cmd.Trigger.ToString(), *Route.From.ToString(), *Edge.Target.ToString(), *Why, *Edge.Guard,
					*Edge.SourceFile, Edge.SourceLine));
			}
		};
	}
#endif
	auto Choice = Frame.Choose(Routes, Input);
	if (Choice.Index == INDEX_NONE && Choice.Candidates != 0)
	{
		Failure = TEXT("Ambiguous route selection in ") + Logical.ToString();
#if WITH_EDITOR
		OnDebugFilter.Broadcast(Failure);
#endif
		return false;
	}

	// Sample the clock before choosing, but dispatch gameplay only up to an interrupt.
	// Death at the exact burst timestamp wins even on a long frame.
	if (Frame.Action && (Skills->Combat() || Skills->Presentation || Skills->Session || Skills->NextMarker < Skills->Markers.Num()))
	{
		double Cutoff = MAX_dbl;
		if (Routes.IsValidIndex(Choice.Index))
		{
			const FName Signal = Routes[Choice.Index].Edge.Trigger;
			if (Signal == TEXT("Combat.Death") || Signal == TEXT("Combat.Stagger"))
			{
				for (const auto& Command : Input.Commands())
				{
					if (Command.Id == Choice.CommandId) { Cutoff = Frame.ActionTime(Command.At); break; }
				}
			}
		}
		if (!Skills->DispatchCombat(Active, Cutoff) || Skills->Current() != Active)
		{
			UpdateSource();
			Choice = {};
			Frame.bCompleted = false;
		}
	}

	TOptional<FDreamSkillRouteTrace> Attempt;
	auto Submit = [&](int32 Index) -> FName
	{
		if (Index != Choice.Index || !Routes.IsValidIndex(Index) || Attempt || Skills->Current() != Frame.Current)
		{
			return NAME_None;
		}
		const auto& Route = Routes[Index];
		auto& Row = Attempt.Emplace();
		Row.From = Route.From;
		Row.Edge = Route.Edge.Id;
		Row.Trigger = Route.Edge.Trigger;
		Row.Window = Route.Edge.Window;
		Row.Priority = Route.Edge.Priority;
		Row.RouteId = Route.StableId;
		Row.bOverride = Route.bOverride;
		Row.Guard = Route.Edge.Guard;
		Row.SourceFile = Route.Edge.SourceFile;
		Row.SourceLine = Route.Edge.SourceLine;
		Row.Now = Now;
		Row.CommandId = Choice.CommandId;
		Row.Candidates = Choice.Candidates;
		for (const auto& Command : Input.Commands())
		{
			if (Command.Id == Choice.CommandId) { Row.InputAt = Command.At; break; }
		}

		// An emergency transition owns this round, including cancellation of a pending request.
		if (Waiting)
		{
			Waiting.Reset();
			Resolved.Reset();
		}
		const auto Reply = Apply(Route.Edge.Target, Context);
		FinishAttempt(Index, Row, Reply, Context);
		if (Frame.bCompleted && Frame.Current == Skills->Current() && !Skills->HasPending() && !Reply.Committed())
		{
			// A rejected branch at the very end cannot keep the old action alive forever.
			Apply(TEXT("Recover"), Context);
			UpdateSource();
		}
		return Logical;
	};

	if (Choice.Index == INDEX_NONE && !Frame.bPending)
	{
		// A simple action may have no explicit completion edge.
		if (Frame.bCompleted) { Apply(TEXT("End"), Context); }
		else if (bWasRecovering && Logical == TEXT("Recover")) { Apply(TEXT("Idle"), Context); }
		UpdateSource();
	}
	const bool bOk = Bridge->Step(Choice.Index, Logical, Submit, Failure);
	if (Decision) { Record(MoveTemp(*Decision)); }
	if (Attempt) { Record(MoveTemp(*Attempt)); }
	if (Logical == TEXT("Dead") || Logical == TEXT("Recover") || Logical == TEXT("Hit")) { Input.Clear(); }
	else { Input.EndRound(Now, Skills->Current(), Waiting ? Waiting->CommandId : 0); }
	if (!bOk || (Choice.Index != INDEX_NONE && !Attempt) || Observed() != Logical)
	{
		if (Failure.IsEmpty()) { Failure = TEXT("Native dispatch did not match the skill host."); }
		// A task may already have committed. Do not replay the same callback after an error.
		bDeferredShutdown = true;
		return false;
	}
	return true;
}
