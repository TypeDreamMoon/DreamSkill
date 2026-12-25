// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillNetComponent.h"

#include "DreamSkillComponent.h"
#include "DreamSkillProfiler.h"
#include "Engine/NetConnection.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "DreamSkillRouter.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"

int32 UDreamSkillNetComponent::ServerBudgetMs() const
{
	if (InputGraceMs <= 0 || !SamePlayer() || GetOwner()->HasLocalNetOwner()) { return 0; }
	// UPlayer::GetPlayerController(World) searches local players only. A server must
	// follow its pinned connection, including the specific child for split screen.
	const auto* Connection = Cast<UNetConnection>(Player.Get());
	auto* Controller = Connection ? Connection->PlayerController.Get() : nullptr;
	if (!IsValid(Controller) || Controller->GetWorld() != GetWorld() || Controller->IsLocalController() ||
		Controller->GetNetOwningPlayerAnyRole() != Connection || Controller->GetNetConnection() != Connection) { return 0; }
	const auto* Info = Controller->GetPlayerState<APlayerState>();
	if (!IsValid(Info) || Info->GetWorld() != GetWorld()) { return 0; }
	const float Ping = Info->GetPingInMilliseconds();
	if (!FMath::IsFinite(Ping) || Ping <= 0.f) { return 0; }
	return FMath::Min3(InputGraceMs, FDreamSkillNetHistory::MaximumMs, FMath::CeilToInt(.5f * FMath::Min(300.f, Ping)) + 16);
}

void UDreamSkillNetComponent::ServerInput_Implementation(FDreamSkillNetInput Input)
{
	// UE dispatches Server RPCs only from the actor's owning connection. Also pin the
	// player and session: the same actor may be repossessed before a packet arrives.
	if (!Routes || bClosing || !SamePlayer() || Input.Session != ReplicatedState.Session
		|| Input.Sequence <= Received) { return; }
	const int64 Arrival = ServerTime();
	if (!Inbound.Take(Arrival)) { return; }
	Received = Input.Sequence;
	if (Queue.Num() >= 32) { return; }

	auto& Entry = Queue.AddDefaulted_GetRef();
	Entry.Input = Input;
	Entry.ArrivalMs = Arrival;
	Entry.TotalLimitMs = FMath::Clamp(InputGraceMs, 0, FDreamSkillNetHistory::MaximumMs);
	// A paired release can follow a press into the next action for normal routing.
	// It cannot claim history from a different source on either side of the queue.
	if (Entry.TotalLimitMs && Input.Execution.IsValid() && Input.Execution == ReplicatedState.Execution &&
		Input.Generation == ReplicatedState.Generation && Input.Revision == ReplicatedState.Revision)
	{
		Entry.NetworkBudgetMs = ServerBudgetMs();
	}
	if (Input.ReleaseOf)
	{
		UE_LOG(LogTemp, Verbose, TEXT("DreamSkill release ingress sequence=%u server=%lld sample=%lld budget=%d"),
			Input.Sequence, Arrival, Input.SampleMs, Entry.NetworkBudgetMs);
	}
}

FName UDreamSkillNetComponent::ValidateInput(const FDreamSkillNetInput& Input, int64 ArrivalMs, int64 Clock) const
{
	if (Input.Session != ReplicatedState.Session) { return TEXT("StaleSource"); }
	if (Input.Contract != LocalContract) { return TEXT("SetChanged"); }
	if (!Bindings.IsValidIndex(Input.Binding)) { return TEXT("UnknownInput"); }
	// Require the original packet freshness window both on arrival and on dispatch.
	if (Clock < ArrivalMs || Input.SampleMs < 0 || Input.SampleMs < Clock - 500 || Input.SampleMs > ArrivalMs + 100)
	{
		UE_LOG(LogTemp, Verbose, TEXT("DreamSkill expired sequence=%u server=%lld sample=%lld"), Input.Sequence, Clock, Input.SampleMs);
		return TEXT("Expired");
	}

	const auto Current = Routes->Skills->Current();
	if (Routes->State() != ReplicatedState.State || Current.ExecutionId != ReplicatedState.Execution ||
		Current.Generation != ReplicatedState.Generation) { return TEXT("StaleSource"); }
	if (Input.ReleaseOf && ServerHeld.FindRef(Input.Binding) != Input.ReleaseOf) { return TEXT("NoPress"); }
	if (Input.Revision != ReplicatedState.Revision || Input.Execution != Current.ExecutionId || Input.Generation != Current.Generation)
	{
		// A quick release may have left the owner before it saw the matching press
		// commit. Carry only that exact press into its immediate committed action.
		// An unrelated transition, interrupt or old session cannot grant this exception.
		const auto* Receipt = AcceptedPresses.Find(Input.Binding);
		if (!Input.ReleaseOf || !Receipt || Receipt->EnteredRevision != ReplicatedState.Revision ||
			Input.ReleaseOf != Receipt->Press.Sequence || Input.Revision != Receipt->Press.Revision ||
			Input.Generation != Receipt->Press.Generation || Input.Execution != Receipt->Press.Execution ||
			Input.SampleMs < Receipt->Press.SampleMs || !Current.ExecutionId.IsValid()) { return TEXT("StaleSource"); }
	}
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
	DSK_PROFILE_SCOPE(Network);
	if (!Routes || bStepping || bClosing) { return false; }
	if (!SamePlayer() || !IsValid(Routes) || !IsValid(Routes->Skills) || !ProfileCurrent() || Routes->Skills->Revision() != ProfileVersion) { Shutdown(); return false; }
	if (NowMs < Routes->NowMs) { return false; }
	bStepping = true;
	ON_SCOPE_EXIT
	{
		bStepping = false;
		if (bClosing) { bClosing = false; Shutdown(); }
	};

	// Snapshot this round's ingress limit. New predictions can arrive during debug
	// callbacks or local resolution; process those at the next authority step.
	const uint32 Through = Received;
	// Input stamps can select a previously observed window, never rewind execution, movement,
	// cost, targets, immunity, or a completed generation. Validate identity before sampling.
	const int64 Clock = ServerTime();
	for (int32 I = 0; I < Queue.Num();)
	{
		if (Queue[I].Input.Sequence > Through) { break; }
		if (Queue[I].CommandId) { ++I; continue; }
		// Router callbacks may enqueue another packet and grow Queue during Push.
		const auto Entry = Queue[I];
		const auto& Packet = Entry.Input;
		FName Reason = ValidateInput(Packet, Entry.ArrivalMs, Clock);
		if (Reason.IsNone())
		{
			const FName Key = Bindings[Packet.Binding];
			const FName Edge = Packet.ReleaseOf ? FName(*(Key.ToString() + TEXT(".Released"))) : Key;
			const int32 TotalLimit = FMath::Min(Entry.TotalLimitMs, InputGraceMs);
			const bool bSameAction = Packet.Revision == ReplicatedState.Revision && Packet.Execution == ReplicatedState.Execution
				&& Packet.Generation == ReplicatedState.Generation;
			const int32 At = bSameAction && Entry.NetworkBudgetMs > 0
				? ServerHistory.SampleQueued(Routes->Skills->Current(), Clock, Entry.ArrivalMs, Packet.SampleMs, Entry.NetworkBudgetMs, TotalLimit)
				: INDEX_NONE;
			const FName Trigger = Routes->InputMap.FindRef(Key);
			const FName Logical = Packet.ReleaseOf ? FName(*(Trigger.ToString() + TEXT(".Released"))) : Trigger;
			if (At >= 0 && InputControls.IsBlocked(ReplicatedState.Slot, ReplicatedState.Action, At, Logical))
			{
				Reason = TEXT("Blocked");
			}
			else
			{
				const uint64 Id = Routes->Push(Edge, NowMs);
				if (bClosing || !IsValid(Routes) || !IsValid(Routes->Skills)) { bClosing = true; return false; }
				Queue[I].CommandId = Id;
			}
			if (Queue[I].CommandId)
			{
				bool bAttached = false;
				if (At >= 0)
				{
					// Preserve ordinary buffering of an early tap. Only attach a stamp if an
					// authored physical window actually contained the server's historical sample.
					const auto* Skill = Profile->FindSkill(ReplicatedState.Slot);
					const auto* Source = Skill ? Skill->FindAction(ReplicatedState.Action) : nullptr;
					if (Source && Routes->Skills->Snapshot().LocalMs < Source->DurationMs && Routes->Routes.ContainsByPredicate([&](const FDreamSkillRoute& Route)
					{
						if (Route.From != ReplicatedState.State || Route.Edge.Trigger != Logical) { return false; }
						const auto* Window = Source->FindWindow(Route.Edge.Window);
						return Window && Window->Contains(At);
					}))
					{
						Routes->Input.SetAuthoritySample(Queue[I].CommandId, At);
						++RecoveredSamples;
						bAttached = true;
					}
				}
				if (Packet.ReleaseOf)
				{
					UE_LOG(LogTemp, Verbose, TEXT("DreamSkill release dispatch sequence=%u server=%lld sample=%lld age=%lld budget=%d historicalLocal=%d window=%d transit=%lld queued=%lld totalLimit=%d"),
						Packet.Sequence, Clock, Packet.SampleMs, Clock - Packet.SampleMs, Entry.NetworkBudgetMs, At, int32(bAttached),
						Entry.ArrivalMs - Packet.SampleMs, Clock - Entry.ArrivalMs, TotalLimit);
				}
				AcceptedPresses.Remove(Packet.Binding);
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
	if (InputGraceMs > 0)
	{
		const auto Cursor = Routes->Skills->Snapshot();
		ServerHistory.Record(Cursor.Handle, Clock, Cursor.LocalMs);
	}
	else { ServerHistory.Clear(); }
	Publish();
	if (Routes->State() == TEXT("Dead") || Routes->State() == TEXT("Hit") || Routes->State() == TEXT("Recover"))
	{
		ServerHeld.Reset();
		AcceptedPresses.Reset();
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
		const auto& Packet = Queue[I].Input;
		const uint32 Seq = Packet.Sequence;
		if (!Packet.ReleaseOf && ServerHeld.FindRef(Packet.Binding) == Seq)
		{
			if (!Reason.IsNone()) { ServerHeld.Remove(Packet.Binding); }
			else if (Packet.Revision + 1 == ReplicatedState.Revision && ReplicatedState.Execution.IsValid())
			{
				AcceptedPresses.Add(Packet.Binding, FPressReceipt{Packet, ReplicatedState.Revision});
			}
		}
		Queue.RemoveAt(I);
		Reply(Seq, Reason);
	}
	return !bClosing;
}
