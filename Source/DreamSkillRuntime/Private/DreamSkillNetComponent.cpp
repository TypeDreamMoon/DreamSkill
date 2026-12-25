// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillNetComponent.h"

#include "DreamSkillComponent.h"
#include "DreamSkillRouter.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/PlatformTime.h"
#include "Net/UnrealNetwork.h"

namespace UE::DreamSkill::Net
{
	static bool Contract(const UDreamSkillSet* Set, TArray<FName>& Keys, FGuid& Id)
	{
		if (!IsValid(Set) || Set->Fingerprint.IsEmpty() || Set->Version < 1 || Set->Inputs.Num() > 256
			|| Set->Inputs.IsEmpty()) { return false; }
		Set->Inputs.GetKeys(Keys);
		Keys.Sort(FNameLexicalLess());
		FString Schema = FString::Printf(TEXT("DreamSkill/2/%s/%d"), *Set->Fingerprint, Set->Version);
		for (FName Key : Keys)
		{
			const FString IA = Key.ToString(), Trigger = Set->Inputs.FindChecked(Key).ToString();
			if (Key.IsNone() || IA.EndsWith(TEXT(".Released")) || IA.Len() + 9 >= NAME_SIZE
				|| !Trigger.StartsWith(TEXT("Input.")) || Trigger.EndsWith(TEXT(".Released"))
				|| Trigger.EndsWith(TEXT(".")) || Trigger.Contains(TEXT("..")) || Trigger.Len() + 9 >= NAME_SIZE) { return false; }
			Schema += TEXT("/") + IA.ToLower() + TEXT("=") + Trigger.ToLower();
		}
		Id = FGuid::NewDeterministicGuid(Schema);
		return true;
	}
}

UDreamSkillNetComponent::UDreamSkillNetComponent()
{
	SetIsReplicatedByDefault(true);
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

void UDreamSkillNetComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UDreamSkillNetComponent, ReplicatedState);
}

bool UDreamSkillNetComponent::SamePlayer() const
{
	const AActor* Owner = GetOwner();
	if (!IsValid(Owner) || !Owner->HasAuthority()) { return false; }
	if (Owner->GetNetMode() == NM_Standalone) { return true; }
	if (!Player.IsValid() || GetOwner()->GetNetOwningPlayerAnyRole() != Player.Get()) { return false; }
	const auto* Connection = Cast<UNetConnection>(Player.Get());
	return Connection ? Connection->GetConnectionState() == USOCK_Open : Owner->HasLocalNetOwner();
}

int64 UDreamSkillNetComponent::ServerTime() const
{
	const UWorld* World = GetWorld();
	const auto* Clock = World->GetGameState();
	const int64 Local = FMath::RoundToInt64(1000. * World->GetTimeSeconds());
	const int64 Synced = Clock ? FMath::RoundToInt64(1000. * Clock->GetServerWorldTimeSeconds()) : Local;
	if (GetNetMode() == NM_Client && Visible.Session.IsValid())
	{
		return InputClock.Estimate(Local, Visible.ServerMs, SnapshotReceivedMs, Clock ? TOptional<int64>(Synced) : TOptional<int64>());
	}
	return Synced;
}

bool UDreamSkillNetComponent::PrepareInputClock()
{
	const AActor* Owner = GetOwner();
	if (bClosing || !IsValid(Owner) || !Visible.Session.IsValid() || !ProfileCurrent()
		|| Visible.Contract != LocalContract || (GetNetMode() != NM_Standalone && !Owner->HasLocalNetOwner())) { return false; }
	if (Owner->HasAuthority()) { return true; }

	const double Real = FPlatformTime::Seconds();
	if (InputClock.Ready(FMath::RoundToInt64(1000. * GetWorld()->GetTimeSeconds()), Real)) { return true; }
	if (const uint32 Serial = InputClock.Request(Visible.Session, Real)) { ServerClockSample(Visible.Session, Serial); }
	return false;
}

void UDreamSkillNetComponent::ServerClockSample_Implementation(FGuid Session, uint32 Serial)
{
	if (!Routes || bClosing || !SamePlayer() || !Serial || Session != ReplicatedState.Session) { return; }
	const double Real = FPlatformTime::Seconds();
	if (Real < NextClockReply) { return; }
	NextClockReply = Real + .2;
	ClientClockSample(Session, Serial, ServerTime());
}

void UDreamSkillNetComponent::ClientClockSample_Implementation(FGuid Session, uint32 Serial, int64 ServerMs)
{
	if (bClosing || !GetOwner() || GetOwner()->HasAuthority() || !GetOwner()->HasLocalNetOwner()
		|| !Session.IsValid() || Visible.Session != Session || Visible.Contract != LocalContract || !ProfileCurrent()) { return; }
	InputClock.Receive(Session, Serial, ServerMs, FMath::RoundToInt64(1000. * GetWorld()->GetTimeSeconds()), FPlatformTime::Seconds());
}

bool UDreamSkillNetComponent::StartAuthority(UDreamSkillComponent* Host, UDreamSkillRouter* Router,
	UDreamSkillSet* Set, UStateTree* Tree, FString& Error)
{
	AActor* Owner = GetOwner();
	TArray<FName> Keys;
	FGuid Id;
	if (Routes || bClosing || bStepping || !IsValid(Owner) || !Owner->HasAuthority() || !IsValid(Router)
		|| Router->GetOwner() != Owner || !UE::DreamSkill::Net::Contract(Set, Keys, Id))
	{
		Error = TEXT("Expected authority, an unused router on this actor and a compiled physical input map.");
		return false;
	}
	Player = Owner->GetNetOwningPlayerAnyRole();
	if (!SamePlayer() || (Owner->GetNetMode() != NM_Standalone && (!Owner->GetIsReplicated() || !GetIsReplicated())))
	{
		Error = TEXT("Start the replicated component after player ownership is established.");
		return false;
	}
	if (IsValid(Host) && Host->GetOwner() == Owner && Host->IsRecovering())
	{
		Error = TEXT("The interrupted host is still recovering. Call Host->Recover() only after server-authorized recovery or respawn.");
		return false;
	}
	if (!InputControls.Bind(*Set, Error) || !Router->Start(Host, Set, Tree, Error)) { return false; }
	Profile = Set;
	ProfileVersion = Set->Version;
	ProfileFingerprint = Set->Fingerprint;
	RecoveredSamples = 0;
	Routes = Router;
	Bindings = MoveTemp(Keys);
	LocalContract = Id;
	Received = 0;
	Inbound = {};
	NextClockReply = 0.;
	FractionMs = 0.;
	SetComponentTickEnabled(true);
	ReplicatedState.Epoch = ++Epoch;
	ReplicatedState.Session = FGuid::NewGuid();
	ReplicatedState.Contract = LocalContract;
	Publish();
	return Routes != nullptr;
}

bool UDreamSkillNetComponent::BindClient(UDreamSkillSet* Set)
{
	if (bClosing || !GetOwner() || GetOwner()->HasAuthority()) { return false; }
	TArray<FName> Keys;
	FGuid Id;
	if (!UE::DreamSkill::Net::Contract(Set, Keys, Id)) { return false; }
	FString Error;
	if (!InputControls.Bind(*Set, Error)) { return false; }
	Profile = Set;
	ProfileVersion = Set->Version;
	ProfileFingerprint = Set->Fingerprint;
	if (Id != LocalContract)
	{
		LocalContract = Id;
		Bindings = MoveTemp(Keys);
		Retire(TEXT("SetChanged"));
	}
	return true;
}

void UDreamSkillNetComponent::Shutdown()
{
	if (bStepping) { bClosing = true; return; }
	if (bClosing) { return; }
	TGuardValue<bool> Closing(bClosing, true);
	if (IsValid(Routes))
	{
		UDreamSkillComponent* Host = Routes->Skills;
		Routes->Shutdown();
		if (IsValid(Host) && Host->IsActiveSkill()) { Host->Stop(Host->Current()); }
		if (IsValid(Host)) { Host->InterruptPresentation(); }
	}
	Routes = nullptr;
	Profile = nullptr;
	ProfileVersion = 0;
	ProfileFingerprint.Reset();
	InputControls = {};
	ServerHistory.Clear();
	InputClock = {};
	Queue.Reset();
	AcceptedPresses.Reset();
	ServerHeld.Reset();
	Player.Reset();
	Bindings.Reset();
	LocalContract = {};
	if (ReplicatedState.Session.IsValid() && GetOwner() && GetOwner()->HasAuthority())
	{
		ReplicatedState = {};
		ReplicatedState.Epoch = ++Epoch;
		GetOwner()->ForceNetUpdate();
		Accept(ReplicatedState);
	}
	if (Visible.Session.IsValid() && GetOwner() && !GetOwner()->HasAuthority())
	{
		// Local teardown must not leave a visible pose behind while a new contract binds.
		const uint64 PreviousEpoch = Visible.Epoch;
		Visible = {};
		Visible.Epoch = PreviousEpoch;
		const auto Empty = Visible;
		OnSnapshot.Broadcast(Empty);
	}
	Retire(TEXT("Disconnected"));
}

void UDreamSkillNetComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	Shutdown();
	Super::EndPlay(Reason);
}

void UDreamSkillNetComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	Shutdown();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void UDreamSkillNetComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	if (Routes)
	{
		if (!IsValid(Routes) || !IsValid(Routes->Skills) || !SamePlayer()) { Shutdown(); return; }
		if (bAutoStep)
		{
			FractionMs += DeltaTime * 1000.;
			const int64 Delta = FMath::FloorToInt64(FractionMs);
			FractionMs -= Delta;
			const int64 Now = Routes->NowMs + Delta;
			const auto Session = ReplicatedState.Session;
			const auto Context = MakeContext ? MakeContext() : FDreamSkillContext{};
			if (ReplicatedState.Session == Session) { StepAuthority(Now, Context); }
		}
	}
	if (Pending.IsEmpty()) { return; }
	if (!ProfileCurrent()) { Retire(TEXT("SetChanged")); return; }
	if (!GetOwner() || (GetNetMode() != NM_Standalone && !GetOwner()->HasLocalNetOwner())) { Retire(TEXT("OwnerChanged")); return; }
	const int64 Now = ServerTime();
	TArray<uint32> Expired;
	for (const auto& Pair : Pending)
	{
		if (Now - Pair.Value.At >= 2000) { Expired.Add(Pair.Key); }
	}
	const auto Expiring = Visible.Session;
	for (uint32 Seq : Expired)
	{
		if (Visible.Session != Expiring) { break; }
		Resolve(Seq, TEXT("Timeout"));
	}
}

bool UDreamSkillNetComponent::FBudget::Take(int64 Now)
{
	if (Now > Last)
	{
		Tokens = FMath::Min(16., Tokens + (Now - Last) * 0.032);
		Last = Now;
	}
	if (Tokens < 1.) { return false; }
	Tokens -= 1.;
	return true;
}

void UDreamSkillNetComponent::Retire(FName Reason)
{
	LocalHeld.Reset();
	auto Removed = MoveTemp(Pending);
	Pending.Reset();
	if (!Routes && IsRegistered()) { SetComponentTickEnabled(false); }
	const auto State = Visible;
	for (const auto& Pair : Removed) { OnResolution.Broadcast(Pair.Value.Id, Reason, State); }
}

void UDreamSkillNetComponent::Resolve(uint32 Sequence, FName Reason)
{
	FLocal Local;
	if (Pending.RemoveAndCopyValue(Sequence, Local))
	{
		if (!Routes && Pending.IsEmpty()) { SetComponentTickEnabled(false); }
		// A successful press can be superseded by the automatic Draw -> Hold step
		// before its acknowledgement arrives. Its eventual physical release is still legal.
		if (!Reason.IsNone() && Reason != TEXT("Superseded") && LocalHeld.FindRef(Local.Binding) == Sequence)
		{
			LocalHeld.Remove(Local.Binding);
		}
		const auto State = Visible;
		OnResolution.Broadcast(Local.Id, Reason, State);
	}
}

void UDreamSkillNetComponent::Accept(const FDreamSkillNetState& State)
{
	if (State.Epoch < Visible.Epoch || (State.Epoch == Visible.Epoch && Visible.Session != State.Session)) { return; }
	const bool bChanged = Visible.Session != State.Session;
	if (!bChanged && (Visible.Revision > State.Revision ||
		(Visible.Revision == State.Revision && (Visible.ServerMs > State.ServerMs || Visible.LocalMs > State.LocalMs ||
			(Visible.ServerMs == State.ServerMs && Visible.LocalMs == State.LocalMs))))) { return; }
	Visible = State;
	if (State.Session.IsValid()) { SnapshotReceivedMs = FMath::RoundToInt64(1000. * GetWorld()->GetTimeSeconds()); }
	if (bChanged)
	{
		Sent = 0;
		Outbound = {};
		InputClock = {};
		Retire(TEXT("SessionChanged"));
	}
	if (Visible.State == TEXT("Dead") || Visible.State == TEXT("Hit") || Visible.State == TEXT("Recover")) { LocalHeld.Reset(); }
	const auto Current = Visible;
	OnSnapshot.Broadcast(Current);
}

void UDreamSkillNetComponent::OnRep_State()
{
	Accept(ReplicatedState);
}

FGuid UDreamSkillNetComponent::PredictInput(FName Input, bool bReleased)
{
	Rejection = NAME_None;
	auto Refuse = [this](FName Why) { Rejection = Why; return FGuid(); };
	if (bClosing || !GetOwner() || !Visible.Session.IsValid() ||
		(GetNetMode() != NM_Standalone && !GetOwner()->HasLocalNetOwner())) { return Refuse(TEXT("NoOwner")); }
	if (Visible.Contract != LocalContract || !ProfileCurrent()) { return Refuse(TEXT("SetChanged")); }
	const int32 Index = Bindings.IndexOfByKey(Input);
	if (Index == INDEX_NONE) { return Refuse(TEXT("UnknownInput")); }
	const uint8 Key = uint8(Index);
	const uint32 Press = bReleased ? LocalHeld.FindRef(Key) : 0;
	if (bReleased && !Press) { return Refuse(TEXT("NoPress")); }
	FDreamSkillNetInput Packet;
	Packet.SampleMs = ServerTime();
	if (Sent == MAX_uint32 || Pending.Num() >= 32 || !Outbound.Take(Packet.SampleMs)) { return Refuse(TEXT("RateLimit")); }
	Packet.Session = Visible.Session;
	Packet.Contract = LocalContract;
	Packet.Execution = Visible.Execution;
	Packet.Generation = Visible.Generation;
	Packet.Revision = Visible.Revision;
	Packet.Sequence = ++Sent;
	Packet.Binding = Key;
	Packet.ReleaseOf = Press;
	if (bReleased) { LocalHeld.Remove(Key); }
	else { LocalHeld.Add(Key, Packet.Sequence); }
	const FGuid Id = FGuid::NewGuid();
	Pending.Add(Packet.Sequence, FLocal{Id, Packet.SampleMs, Packet.Revision, Press, Key});
	SetComponentTickEnabled(true);
	if (GetOwner()->HasAuthority()) { ServerInput_Implementation(Packet); }
	else { ServerInput(Packet); }
	OnPrediction.Broadcast(Id, Input, bReleased);
	return Id;
}

void UDreamSkillNetComponent::ClientResult_Implementation(uint32 Sequence, FName Reason, FDreamSkillNetState Result)
{
	if (Result.Session != Visible.Session || Result.Epoch != Visible.Epoch || Result.Contract != LocalContract || !Pending.Contains(Sequence)) { return; }
	const auto Press = Pending.FindRef(Sequence);
	if (Reason.IsNone() && !Press.ReleaseOf && Result.Execution.IsValid() && Result.Revision == Press.Revision + 1 &&
		Result.Revision >= Visible.Revision && Result.Epoch == Visible.Epoch)
	{
		// A release may be awaiting the very next routing round when its press is
		// acknowledged. Keep the reversible pose until that release gets its own reply.
		for (auto& Pair : Pending)
		{
			auto& Local = Pair.Value;
			if (Local.ReleaseOf == Sequence && Local.Binding == Press.Binding && Local.Revision == Press.Revision)
			{
				Local.Revision = Result.Revision;
			}
		}
	}
	Accept(Result);
	// Replication may already show a later action or death. Never adopt that pose as
	// confirmation of the old preview, even if the old command did commit on the server.
	if (Result.Session != Visible.Session || Result.Contract != LocalContract) { return; }
	if (Reason.IsNone() && Result.Revision < Visible.Revision) { Reason = TEXT("Superseded"); }
	Resolve(Sequence, Reason);
}
