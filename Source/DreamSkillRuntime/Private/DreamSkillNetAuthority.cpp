// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillNetComponent.h"

#include "DreamSkillComponent.h"
#include "DreamSkillRouter.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"

void UDreamSkillNetComponent::ServerInput_Implementation(FDreamSkillNetInput Input)
{
	// UE dispatches Server RPCs only from the actor's owning connection. Also pin the
	// player and session: the same actor may be repossessed before a packet arrives.
	if (!Routes || bClosing || !SamePlayer() || Input.Session != ReplicatedState.Session
		|| Input.Sequence <= Received || !Inbound.Take(ServerTime())) { return; }
	Received = Input.Sequence;
	if (Queue.Num() < 32) { Queue.Add(FQueued{Input}); }
}

FName UDreamSkillNetComponent::ValidateInput(const FDreamSkillNetInput& Input) const
{
	if (Input.Contract != LocalContract) { return TEXT("SetChanged"); }
	if (!Bindings.IsValidIndex(Input.Binding)) { return TEXT("UnknownInput"); }
	const int64 Clock = ServerTime();
	if (Input.SampleMs < 0 || Input.SampleMs < Clock - 500 || Input.SampleMs > Clock + 100) { return TEXT("Expired"); }

	const auto Current = Routes->Skills->Current();
	if (Input.Revision != ReplicatedState.Revision || Input.Execution != Current.ExecutionId ||
		Input.Generation != Current.Generation || Routes->State() != ReplicatedState.State) { return TEXT("StaleSource"); }
	if (Input.ReleaseOf && ServerHeld.FindRef(Input.Binding) != Input.ReleaseOf) { return TEXT("NoPress"); }
	return NAME_None;
}

void UDreamSkillNetComponent::Reply(uint32 Sequence, FName Reason)
{
	if (bClosing || !SamePlayer()) { return; }
	if (GetNetMode() == NM_Standalone || GetOwner()->HasLocalNetOwner())
	{
		ClientResult_Implementation(Sequence, Reason, ReplicatedState);
	}
	else { ClientResult(Sequence, Reason, ReplicatedState); }
}

void UDreamSkillNetComponent::Publish()
{
	const auto Cursor = Routes->Skills->Snapshot();
	auto& State = ReplicatedState;
	const bool bChanged = State.Execution != Cursor.Handle.ExecutionId || State.Generation != Cursor.Handle.Generation
		|| State.State != Routes->State();
	const int64 Now = ServerTime();
	if (!bChanged && (Cursor.LocalMs == State.LocalMs || Now - State.ServerMs < 100)) { return; }
	if (bChanged)
	{
		++State.Revision;
		State.Execution = Cursor.Handle.ExecutionId;
		State.Generation = Cursor.Handle.Generation;
		State.Version = Cursor.Handle.Version;
		State.Action = Cursor.Handle.ActionId;
		State.State = Routes->State();
		State.Slot = Cursor.Slot;
		GetOwner()->ForceNetUpdate();
	}
	State.LocalMs = Cursor.LocalMs;
	State.ServerMs = Now;
	Accept(State);
}

bool UDreamSkillNetComponent::StepAuthority(int64 NowMs, const FDreamSkillContext& Context)
{
	if (!Routes || bStepping || bClosing || NowMs < Routes->NowMs) { return false; }
	if (!SamePlayer() || !IsValid(Routes) || !IsValid(Routes->Skills)) { Shutdown(); return false; }
	bStepping = true;
	ON_SCOPE_EXIT
	{
		bStepping = false;
		if (bClosing) { bClosing = false; Shutdown(); }
	};

	// Sample times only bound freshness. A client cannot rewind a window or advance the server.
	for (int32 I = 0; I < Queue.Num();)
	{
		FQueued& Entry = Queue[I];
		if (Entry.CommandId) { ++I; continue; }
		const auto& Packet = Entry.Input;
		FName Reason = ValidateInput(Packet);
		if (Reason.IsNone())
		{
			const FName Key = Bindings[Packet.Binding];
			const FName Edge = Packet.ReleaseOf ? FName(*(Key.ToString() + TEXT(".Released"))) : Key;
			Entry.CommandId = Routes->Push(Edge, NowMs);
			if (Entry.CommandId)
			{
				if (Packet.ReleaseOf) { ServerHeld.Remove(Packet.Binding); }
				else { ServerHeld.Add(Packet.Binding, Packet.Sequence); }
				++I;
				continue;
			}
			Reason = TEXT("Blocked");
		}
		const uint32 Seq = Packet.Sequence;
		Queue.RemoveAt(I);
		Reply(Seq, Reason);
		if (bClosing) { return false; }
	}

	if (!Routes->Step(NowMs, Context) || !IsValid(Routes->Skills) || !SamePlayer() || bClosing)
	{
		bClosing = true;
		return false;
	}
	Publish();
	if (Routes->State() == TEXT("Dead") || Routes->State() == TEXT("Hit") || Routes->State() == TEXT("Recover"))
	{
		ServerHeld.Reset();
	}

	// A transient refusal can be retried during the input buffer. Resolve only after
	// consumption or removal, including async backend decisions and superseded taps.
	for (int32 I = 0; I < Queue.Num() && !bClosing;)
	{
		const uint64 Id = Queue[I].CommandId;
		if (!Id || Routes->Input.Commands().ContainsByPredicate([Id](const FDreamSkillCommand& Cmd) { return Cmd.Id == Id; }))
		{
			++I;
			continue;
		}
		FName Reason = TEXT("NotConsumed");
		const auto& Trace = Routes->Trace();
		for (int32 Row = Trace.Num() - 1; Row >= 0; --Row)
		{
			if (Trace[Row].CommandId != Id) { continue; }
			if (Trace[Row].bConsumed) { Reason = NAME_None; }
			else if (!Trace[Row].Reason.IsNone()) { Reason = Trace[Row].Reason; }
			break;
		}
		const uint32 Seq = Queue[I].Input.Sequence;
		Queue.RemoveAt(I);
		Reply(Seq, Reason);
	}
	return !bClosing;
}
