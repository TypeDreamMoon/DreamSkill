// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillComponent.h"
#include "DreamSkillProfiler.h"
#include "DreamSkillScheduler.h"
#include "DreamSkillTrackRun.h"
#include "DreamSkillSessionPrivate.h"
#include "GameFramework/Actor.h"
#include "DreamSkillAnimationDriver.h"
#include "DreamSkillCombatDriver.h"
#include "DreamSkillPresentationDriver.h"

namespace UE::DreamSkill::Execution
{
	static bool IsCosmetic(const FString& Call)
	{
		int32 Open;
		if (!Call.FindChar(TEXT('('), Open)) { return false; }
		const FString Verb = Call.Left(Open).TrimStartAndEnd();
		return Verb == TEXT("SpawnFX") || Verb == TEXT("Sound") || Verb == TEXT("Shake") || Verb == TEXT("HitStop");
	}
}

FDreamSkillReply UDreamSkillComponent::Reject(FName Reason) const
{
	return {Active && Backend->IsLive(Current()) ? EDreamSkillResult::RejectedAlive : EDreamSkillResult::RejectedStopped, Reason};
}

FName UDreamSkillComponent::Prepare(FAttempt& Attempt, FName Slot, const FDreamSkillContext& Context, bool bPassive, FName InitialAction) const
{
	if (!Backend || bResetRequested) { return TEXT("Unequipped"); }
	if (bRecovering) { return TEXT("Recovering"); }
	if (Pending) { return TEXT("Pending"); }
	const auto* Publication = Equipped.Find(Slot);
	if (!Publication) { return TEXT("UnknownSlot"); }
	if (bPassive != (*Publication)->Acquire()->bPassive) { return TEXT("WrongActivation"); }
	if (Foreground == Slot) { return TEXT("AlreadyRunning"); }

	Attempt.Previous = Current();
	Attempt.Candidate = MakeUnique<FDreamSkillExecution>();
	if (!Attempt.Candidate->Begin(OwnerId, **Publication, InitialAction)) { return TEXT("InvalidEntry"); }
	auto& Data = Attempt.Data;
	Data.Handle = Attempt.Candidate->GetHandle();
	Data.Slot = Slot;
	Data.RequestId = FGuid::NewGuid();
	Data.FrameRate = EquippedFrameRate;
	Data.Definition = Attempt.Candidate->GetDefinition();
	Data.Context = Context;
	if (bPassive && !Data.Action()->bInstant) { return TEXT("UnsupportedPassiveDuration"); }
	return NAME_None;
}

FName UDreamSkillComponent::Check(FAttempt& Attempt) const
{
	const auto& Data = Attempt.Data;
	if (!Data.Definition->bPassive)
	{
		const auto* Endpoint = GetOwner()->FindComponentByClass<UDreamSkillPairParticipant>();
		if (Endpoint && Endpoint->IsPaired()) { return TEXT("PairLocked"); }
	}
	if (!Data.bInternal)
	{
		const FName Reason = Eligibility.Check(*Data.Definition, Data.Context, *Backend);
		if (!Reason.IsNone()) { return Reason; }
	}
	for (const auto& Handler : Data.Action()->Handlers)
	{
		if (Handler.Event == TEXT("Execute") && !Execute)
		{
			for (const auto& Call : Handler.Calls)
			{
				if (!IsValid(Presentation) || !UE::DreamSkill::Execution::IsCosmetic(Call)) { return TEXT("MissingExecutor"); }
			}
		}
	}
	if (!Data.Action()->Tracks.IsEmpty())
	{
		Attempt.Tracks = MakeShared<FDreamSkillTrackRun>();
		const FName Denial = Attempt.Tracks->Prepare(*const_cast<UDreamSkillComponent*>(this), Data);
		if (!Denial.IsNone()) { return Denial; }
	}
	const FName Binding = OpenSession(Attempt);
	if (!Binding.IsNone()) { return Binding; }
	if (bResetRequested) { return TEXT("Unequipped"); }
	const FName Reason = Backend->Query(Data);
	if (!Reason.IsNone() || Data.Action()->bInstant) { return Reason; }
	if (AnimationDriver && !Data.Action()->Pair.bEnabled)
	{
		const FName Problem = AnimationDriver->Prepare(Data, Attempt.Animation);
		if (!Problem.IsNone()) { return Problem; }
	}
	if (CombatDriver)
	{
		const int64 Elapsed = Data.bInternal ? ElapsedBeforeAction + Active->GetLocalTimeMs() : 0;
		return IsValid(CombatDriver) ? CombatDriver->Prepare(Data, Elapsed, Attempt.Combat) : FName(TEXT("MissingCombat"));
	}
	return NAME_None;
}

FName UDreamSkillComponent::Query(FName Slot, const FDreamSkillContext& Context) const
{
	if (bBusy) { return TEXT("Busy"); }
	// A project resolver can synchronously call back into the host, even in a preview.
	// Use the normal transaction guard so teardown is deferred until the candidate is gone.
	FScope Guard(*const_cast<UDreamSkillComponent*>(this));
	FAttempt Attempt;
	const FName Reason = Prepare(Attempt, Slot, Context, false);
	return Reason.IsNone() ? Check(Attempt) : Reason;
}

FDreamSkillReply UDreamSkillComponent::Request(FName Slot, const FDreamSkillContext& Context)
{
	const auto Reply = RequestAt(Slot, NAME_None, Context);
#if WITH_EDITOR
	OnDebugEvent.Broadcast(TEXT("Request"), Slot, Reply.Reason);
#endif
	return Reply;
}

FDreamSkillReply UDreamSkillComponent::RequestAt(FName Slot, FName Action, const FDreamSkillContext& Context)
{
	if (bBusy) { return Reject(TEXT("Busy")); }
	DSK_PROFILE_NAMED(Execution, Slot);
	FScope Guard(*this);
	FAttempt Attempt;
	const FName Reason = Prepare(Attempt, Slot, Context, false, Action);
	if (!Reason.IsNone()) { return Reject(Reason); }
	return Submit(MoveTemp(Attempt));
}

FDreamSkillReply UDreamSkillComponent::Trigger(FName Slot, const FDreamSkillContext& Context, double Roll)
{
	if (bBusy) { return Reject(TEXT("Busy")); }
	DSK_PROFILE_NAMED(Execution, Slot);
	FScope Guard(*this);
	FAttempt Attempt;
	FName Reason = Prepare(Attempt, Slot, Context, true);
	if (Reason.IsNone()) { Reason = Eligibility.Trigger(*Attempt.Data.Definition, Context, *Backend, Roll); }
	if (!Reason.IsNone()) { return Reject(Reason); }
	return Submit(MoveTemp(Attempt));
}

FDreamSkillReply UDreamSkillComponent::EnterAction(const FDreamSkillActionHandle& Expected, FName Action)
{
	if (bBusy || Pending) { return Reject(TEXT("Busy")); }
	DSK_PROFILE_NAMED(Execution, Action);
	if (!Active || !Active->IsCurrent(Expected)) { return Reject(TEXT("StaleAction")); }
	FScope Guard(*this);
	if (Expected.Generation == MAX_uint32 || !Active->GetDefinition()->FindAction(Action))
	{
		return Reject(TEXT("UnknownAction"));
	}
	FAttempt Attempt;
	Attempt.Previous = Expected;
	auto& Data = Attempt.Data;
	Data.Definition = Active->GetDefinition();
	Data.RequestId = FGuid::NewGuid();
	Data.FrameRate = EquippedFrameRate;
	Data.Handle = Expected;
	++Data.Handle.Generation;
	Data.Handle.ActionId = Action;
	Data.bInternal = true;
	Data.Slot = Foreground;
	return Submit(MoveTemp(Attempt));
}

FDreamSkillReply UDreamSkillComponent::Submit(FAttempt&& Attempt)
{
	Attempt.Data.Sequence = Backend->NextSequence++;
	FName Reason = Check(Attempt);
	FString Error;
	if (Reason.IsNone() && !bResetRequested && Attempt.CandidateSession && !Attempt.CandidateSession->Reserve(Error, Attempt.Data.bInternal ? Session.Get() : nullptr))
	{
		UE_LOG(LogTemp, Verbose, TEXT("DreamSkill reservation failed: %s"), *Error);
		Reason = TEXT("RoleReservation");
	}
	if (Reason.IsNone() && Attempt.Tracks && !Attempt.Tracks->Valid()) { Reason = TEXT("TrackUnavailable"); }
	FDreamSkillReply Reply = Reason.IsNone() && !bResetRequested ? Backend->Request(Attempt.Data) : Reject(Reason);
	if (Reply.Result == EDreamSkillResult::Pending)
	{
		// A cross-host request raised during dispatch starts its deadline next pass.
		if (auto* WorldClock = Scheduler.Get(); WorldClock && WorldClock->bDispatching) { WorldClock->Sleep(*this); }
		if (!Active) { FractionMs = 0; }
		RemainingMs = FMath::Max(1, TimeoutMs);
		Pending.Emplace(MoveTemp(Attempt));
		return Reply;
	}
	return Resolve(MoveTemp(Attempt), Reply);
}

FDreamSkillReply UDreamSkillComponent::Resolve(FAttempt&& Attempt, FDreamSkillReply Reply)
{
	using E = EDreamSkillResult;
	const auto& Data = Attempt.Data;
	const auto& Handle = Data.Handle;
	const bool bRunning = Reply.Result == E::CommittedRunning;
	const bool bPassive = Data.Definition->bPassive;
	FString Error;
	const bool bLost = Active && (DeferredEnd.IsSet() || !Backend->IsLive(Current()));
	if (!Reply.Committed() && Reply.Result != E::Faulted)
	{
		if (bLost) { Close(true, false); }
		Reply = Reject(Reply.Reason);
	}
	else if (!Reply.Committed() || bResetRequested || bRunning == Data.Action()->bInstant ||
		(Attempt.Tracks && !Attempt.Tracks->Valid()) ||
		(Attempt.CandidateSession && !Attempt.CandidateSession->Step(0, Error)) ||
		(bRunning && !Backend->IsLive(Handle)) || (Data.bInternal && (!Active || DeferredEnd.IsSet())))
	{
		// A committed fault cannot be retried as a free rejection.
		if (Backend->IsLive(Handle)) { Backend->Stop(Handle, true); }
		if (!bPassive)
		{
			Close(true, true);
			bRecovering = true;
		}
		Reply = {E::Faulted, Reply.Reason.IsNone() ? FName(TEXT("CommitLost")) : Reply.Reason};
	}
	else
	{
		if (!bPassive)
		{
			if (TrackRun) { TrackRun->Finish(true); }
			TrackRun = MoveTemp(Attempt.Tracks);
		}
		if (!bPassive && Active && IsValid(Presentation)) { Presentation->EndAction(Attempt.Previous, false); }
		if (!bPassive && Active && IsValid(CombatDriver))
		{
			CombatDriver->EndAction(Attempt.Previous, !Data.bInternal);
		}
		if (!bPassive && bPlayingAnimation)
		{
			bPlayingAnimation = false;
			AnimationDriver->Stop(Attempt.Previous);
		}
		if (!bPassive) { Session = MoveTemp(Attempt.CandidateSession); }
		if (Data.bInternal)
		{
			// Only the backend's generation changed during commit. Keep the original pinned definition.
			ElapsedBeforeAction += Active->GetLocalTimeMs();
			Active->EnterAction(Attempt.Previous, Handle.ActionId);
		}
		else if (!bPassive)
		{
			ElapsedBeforeAction = 0;
			auto Previous = MoveTemp(Active);
			DeferredEnd.Reset();
			Active = MoveTemp(Attempt.Candidate);
			Foreground = Data.Slot;
			if (Previous)
			{
				Previous->Finish(Attempt.Previous);
				if (!bLost) { Backend->Stop(Attempt.Previous, true); }
				OnFinished.Broadcast(Attempt.Previous);
			}
		}
		if (!bPassive)
		{
			FractionMs = 0;
			BeginMarkers(*Data.Action());
		}
		if (!Data.bInternal) { OnStarted.Broadcast(Handle); }
		if (bRunning && Attempt.Animation)
		{
			bPlayingAnimation = AnimationDriver->Play(Data, *Attempt.Animation, *Backend);
			if (!bPlayingAnimation) { Reply = {E::Faulted, TEXT("AnimationStartFailed")}; }
		}
		if (Reply.Committed() && bRunning && IsValid(Presentation) && !DeferredEnd.IsSet() && !bResetRequested)
		{
			Presentation->BeginAction(Data);
		}
		if (Reply.Committed() && bRunning && !Markers.IsEmpty() && !CrossMarkers(Handle, 0))
		{
			Reply = {E::Faulted, TEXT("EntryMarkerLost")};
		}
		if (Reply.Committed() && bRunning && TrackRun &&
			(bResetRequested || DeferredEnd.IsSet() || !TrackRun->Advance(0)))
		{
			Reply = {E::Faulted, TEXT("TrackStartFailed")};
		}
		if (Reply.Committed() && bRunning && CombatDriver &&
			(!IsValid(CombatDriver) || !CombatDriver->BeginAction(Data, Attempt.Combat)))
		{
			Reply = {E::Faulted, TEXT("CombatStartFailed")};
		}
		if (Reply.Committed() && bRunning && Session && Session->Pair &&
			(bResetRequested || DeferredEnd.IsSet() || !Session->Pair->Begin(this)))
		{
			Reply = {E::Faulted, TEXT("PairStartFailed")};
		}
		if (Reply.Committed()) { OnActionEntered.Broadcast(Handle); }
		for (const auto& Handler : Data.Action()->Handlers)
		{
			if (!Reply.Committed() || Handler.Event != TEXT("Execute") || Handler.Calls.IsEmpty()) { continue; }
			// Preserve legacy executors when no presentation component is bound.
			TArray<FString> Gameplay, Cosmetics;
			for (const auto& Call : Handler.Calls)
			{
				(IsValid(Presentation) && UE::DreamSkill::Execution::IsCosmetic(Call) ? Cosmetics : Gameplay).Add(Call);
			}
			if (!Gameplay.IsEmpty() && (!Execute || !Execute(Data, Gameplay)))
			{
				Reply = {E::Faulted, TEXT("ExecutionFailed")};
				break;
			}
			if (!Cosmetics.IsEmpty() && IsValid(Presentation))
			{
				FDreamSkillNotice Notice{Handle, FGuid::NewGuid(), {}, MoveTemp(Cosmetics)};
				if (bRunning) { NotifyPresentation(Notice); }
				else { Presentation->NotifyInstant(Notice); }
			}
		}
		if (bPassive)
		{
			Attempt.Candidate->Finish(Handle);
			Attempt.CandidateSession.Reset();
			OnFinished.Broadcast(Handle);
		}
		else if (!bRunning || Reply.Result == E::Faulted)
		{
			Close(Reply.Result == E::Faulted, bRunning);
		}
	}
	Attempt.CandidateSession.Reset();
	OnDecision.Broadcast(Data.RequestId, Handle, Reply);
	return Reply;
}

void UDreamSkillComponent::Receive(FGuid Id, FDreamSkillActionHandle Handle, FDreamSkillReply Reply)
{
	if (!Backend || Reply.Result == EDreamSkillResult::Pending) { return; }
	DSK_PROFILE_NAMED(Execution, Handle.ActionId);
	if (!Pending || Pending->Data.RequestId != Id || Pending->Data.Handle != Handle)
	{
		// Do not cancel a duplicate delivery for the current execution or another host.
		if (Reply.Result == EDreamSkillResult::CommittedRunning && Handle.Owner == OwnerId
			&& Handle != Current() && (!Pending || Pending->Data.Handle != Handle) && Backend->IsLive(Handle))
		{
			Backend->Stop(Handle, true);
		}
		return;
	}
	if (bBusy) { return; }
	FScope Guard(*this);
	FAttempt Attempt = MoveTemp(Pending.GetValue());
	Pending.Reset();
	Resolve(MoveTemp(Attempt), Reply);
}

void UDreamSkillComponent::AbortPending()
{
	if (!Pending) { return; }
	const auto Id = Pending->Data.RequestId;
	const auto Handle = Pending->Data.Handle;
	Pending.Reset();
	Backend->Abort(Id);
	OnDecision.Broadcast(Id, Handle, Reject(TEXT("Aborted")));
}

void UDreamSkillComponent::AdvancePending(int32 DeltaMs)
{
	if (!Pending || bBusy || DeltaMs <= 0) { return; }
	FScope Guard(*this);
	RemainingMs -= DeltaMs;
	if (RemainingMs <= 0) { AbortPending(); }
}
