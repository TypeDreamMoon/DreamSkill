// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillRouter.h"

#include "DreamSkillComponent.h"
#include "DreamSkillTreeBridge.h"

bool UDreamSkillRouter::Start(UDreamSkillComponent* Host, UDreamSkillSet* Set, UStateTree* Tree, FString& Error)
{
	Error.Reset();
	if (Skills || bInStep || !IsValid(Host) || Host->GetOwner() != GetOwner() || !Host->Backend ||
		Host->ClockOwner.IsValid() || Host->bBusy || Host->HasPending() || Host->IsRecovering() || Host->IsActiveSkill() ||
		!IsValid(Set) || Set->Fingerprint.IsEmpty() || Host->EquippedFingerprint != Set->Fingerprint)
	{
		Error = TEXT("Routing requires an idle, equipped component on this actor and its matching compiled set.");
		return false;
	}
	if (!Set->Validate(Error)) { return false; }
	Bridge = NewObject<UDreamSkillTreeBridge>(this);
	if (!Bridge->Start(Tree, GetOwner(), Set->Fingerprint, TEXT("Idle"), Error))
	{
		Bridge = nullptr;
		return false;
	}
	Skills = Host;
	Skills->ClockOwner = this;
	Skills->SetComponentTickEnabled(false);
	Listener = Skills->OnDecision.AddUObject(this, &UDreamSkillRouter::OnDecision);
	Routes = Set->Routes;
	InputMap = Set->Inputs;
	Input.Reset(Set->InputBufferMs);
	Failure.Reset();
	NowMs = Started = 0;
	ConsumptionCount = InputCount = 0;
	Logical = TEXT("Idle");
	History.Reset();
	return true;
}

void UDreamSkillRouter::Shutdown()
{
	if (bInStep) { bDeferredShutdown = true; return; }
	// Abort can invoke project listeners, which may request another shutdown.
	TGuardValue<bool> Guard(bInStep, true);
	if (Skills)
	{
		Skills->OnDecision.Remove(Listener);
		if (Skills->ClockOwner.Get() == this)
		{
			Skills->DropRevision();
			Skills->ClockOwner.Reset();
			if (Skills->HasPending() && !Skills->bBusy)
			{
				UDreamSkillComponent::FScope Scope(*Skills);
				Skills->AbortPending();
			}
			Skills->SetComponentTickEnabled(Skills->IsActiveSkill() || Skills->HasPending());
		}
		Skills = nullptr;
	}
	if (Bridge) { Bridge->Stop(); Bridge = nullptr; }
	Input.Clear();
	InputMap.Reset();
	Routes.Reset();
	Grants.Reset();
	Active = {};
	Waiting.Reset();
	Resolved.Reset();
	Logical = NAME_None;
	bDeferredShutdown = false;
}

void UDreamSkillRouter::EndPlay(const EEndPlayReason::Type Reason)
{
	Shutdown();
	Super::EndPlay(Reason);
}

void UDreamSkillRouter::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	Shutdown();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

FName UDreamSkillRouter::Leaf() const
{
	return Bridge ? Bridge->GetLeaf() : NAME_None;
}

FName UDreamSkillRouter::Observed() const
{
	return Bridge ? Bridge->GetObservedState() : NAME_None;
}

uint64 UDreamSkillRouter::Push(FName Trigger, int64 At)
{
	if (!Skills || Skills->ClockOwner.Get() != this || bInStep || At < NowMs || Logical == TEXT("Dead"))
	{
#if WITH_EDITOR
		OnDebugInput.Broadcast(Trigger, At, 0);
#endif
		return 0;
	}
	// Both the authored input symbol (IA_Bow) and the logical trigger can be submitted.
	FString Base = Trigger.ToString();
	const bool bReleased = Base.RemoveFromEnd(TEXT(".Released"));
	if (const FName* Mapped = InputMap.Find(FName(*Base)))
	{
		Trigger = bReleased ? FName(*(Mapped->ToString() + TEXT(".Released"))) : *Mapped;
	}
	const uint64 Id = Input.Push(Trigger, At, Skills->Current());
#if WITH_EDITOR
	OnDebugInput.Broadcast(Trigger, At, Id);
#endif
	return Id;
}

bool UDreamSkillRouter::Grant(const FDreamSkillActionHandle& Expected, FName Name)
{
	if (!Skills || Skills->ClockOwner.Get() != this || !Skills->IsActiveSkill() || Expected != Skills->Current() || Expected != Active ||
		Name.IsNone() || Grants.Contains(Name)) { return false; }
	Grants.Add(Name);
#if WITH_EDITOR
	Skills->OnDebugEvent.Broadcast(TEXT("Grant"), Name, NAME_None);
#endif
	return true;
}

void UDreamSkillRouter::UpdateSource()
{
	const auto Current = Skills->Current();
	if (Current != Active)
	{
		Grants.Reset();
		Active = Current;
		Started = NowMs;
		if (Skills->IsActiveSkill())
		{
			Logical = FName(*(Skills->ActiveSlot().ToString() + TEXT(".") + Current.ActionId.ToString()));
		}
		else if (Logical != TEXT("Dead") && Logical != TEXT("Hit"))
		{
			Logical = Skills->IsRecovering() ? TEXT("Recover") : TEXT("Idle");
		}
	}
	if (Skills->IsRecovering() && Logical != TEXT("Dead") && Logical != TEXT("Hit")) { Logical = TEXT("Recover"); }
}

void UDreamSkillRouter::OnDecision(FGuid Id, FDreamSkillActionHandle Handle, FDreamSkillReply Reply)
{
	// Called inside the host's mutation guard. Process the result on the next routing step.
	if (Waiting && Waiting->RequestId == Id && !Resolved) { Resolved = Reply; }
}

FDreamSkillReply UDreamSkillRouter::Apply(FName Target, const FDreamSkillContext& Context)
{
	using E = EDreamSkillResult;
	if (Target == TEXT("End") || Target == TEXT("Idle") || Target == TEXT("Dead") || Target == TEXT("Hit") || Target == TEXT("Recover"))
	{
		if (Target == TEXT("Dead")) { Skills->InterruptPresentation(); }
		const bool bInterrupted = Target == TEXT("Dead") || Target == TEXT("Hit") || Target == TEXT("Recover");
		if (Skills->IsActiveSkill())
		{
			if (!Skills->Stop(Skills->Current(), bInterrupted)) { return {E::RejectedAlive, TEXT("StopFailed")}; }
		}
		else if (Skills->HasPending())
		{
			UDreamSkillComponent::FScope Scope(*Skills);
			Skills->AbortPending();
		}
		if (!bInterrupted && Skills->IsRecovering()) { Skills->Recover(); }
		Logical = Target == TEXT("End") ? FName(TEXT("Idle")) : Target;
		return {E::CommittedFinished, NAME_None};
	}

	FString Slot, Action;
	if (!Target.ToString().Split(TEXT("."), &Slot, &Action))
	{
		return {E::RejectedStopped, TEXT("UnknownTarget")};
	}
	const FName Key(*Slot);
	if (Key == Skills->ActiveSlot()) { return Skills->EnterAction(Skills->Current(), FName(*Action)); }
	return Skills->RequestAt(Key, FName(*Action), Context);
}

void UDreamSkillRouter::FinishAttempt(int32 Index, FDreamSkillRouteTrace& Row, FDreamSkillReply Reply,
	const FDreamSkillContext& Context)
{
	using E = EDreamSkillResult;
	const auto& Edge = Routes[Index].Edge;
	Row.Reason = Reply.Reason;
	if (!Row.bFallback && Reply.Result == E::RejectedAlive && !Edge.Fallback.IsNone() && Skills->Current() == Active)
	{
		Row.bFallback = true;
		Reply = Apply(Edge.Fallback, Context);
	}
	Row.Result = Reply.Result;
	if (Reply.Result == E::Pending)
	{
		Row.RequestId = Skills->Snapshot().PendingId;
		WaitingIndex = Index;
		Waiting = Row;
	}
	else if (Reply.Committed())
	{
		Row.bConsumed = Row.CommandId != 0 && (Reply.Result == E::CommittedRunning && !Row.bFallback
			? Input.ConsumeStarted(Row.CommandId, Skills->Current(), NowMs) : Input.Consume(Row.CommandId));
		if (Row.bConsumed)
		{
			++ConsumptionCount;
			if (Row.Trigger.ToString().StartsWith(TEXT("Input."))) { ++InputCount; }
		}
	}
	else
	{
		Input.Tried(Row.CommandId);
		if (Reply.Result == E::Faulted || (!Edge.Fallback.IsNone() && !Skills->IsActiveSkill() && Row.From != TEXT("Idle")))
		{
			Logical = TEXT("Recover");
		}
	}
	UpdateSource();
}

void UDreamSkillRouter::Record(FDreamSkillRouteTrace Row)
{
	Row.Leaf = Leaf();
	Row.To = Logical;
	if (History.Num() >= 256) { History.RemoveAt(0, 1, EAllowShrinking::No); }
	History.Add(MoveTemp(Row));
#if WITH_EDITOR
	OnDebugRoute.Broadcast(History.Last());
#endif
}
