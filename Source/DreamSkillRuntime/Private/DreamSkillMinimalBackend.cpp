// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillMinimalBackend.h"
#include "GameFramework/Actor.h"

namespace UE::DreamSkill::Minimal
{
	static bool CanServe(const AActor* Actor)
	{
		return IsValid(Actor) && !Actor->IsTemplate() && !Actor->IsActorBeingDestroyed() &&
			Actor->HasAuthority() && Actor->GetNetMode() != NM_Client;
	}
}

bool UDreamSkillMinimalBackend::Equip(AActor* Owner, const UDreamSkillSet& Set, FString& Error)
{
	Error.Reset();
	if (bBusy || !Slots.IsEmpty() || !UE::DreamSkill::Minimal::CanServe(Owner) ||
		(!Set.Backend.IsNone() && Set.Backend != Kind()) || !Set.Validate(Error))
	{
		if (Error.IsEmpty()) { Error = TEXT("Expected an authoritative owner, compatible set and free minimal backend."); }
		return false;
	}
	Authority = Owner;
	for (const auto& Pair : Set.Skills) { Slots.Add(Pair.Key, Pair.Value->Definition.SkillId); }
	return true;
}

void UDreamSkillMinimalBackend::Reset()
{
	Authority.Reset();
	Slots.Reset();
	Running.Reset();
	Pending = {};
	Expiry.Reset();
	LastCommitMs = 0;
	// Release project closures. Retain balances and the sequence watermark across re-equips.
	Effects.Reset();
	CanCommit = nullptr;
}

FName UDreamSkillMinimalBackend::Check(const FDreamSkillRequest& In, TMap<FName, float>& Prices, FDispatch* Dispatch) const
{
	if (!UE::DreamSkill::Minimal::CanServe(Authority.Get())) { return TEXT("Authority"); }
	const auto* Action = In.Action();
	const auto& Handle = In.Handle;
	if (!Action || !Handle.Owner.IsValid() || !Handle.ExecutionId.IsValid() || !In.RequestId.IsValid() ||
		Handle.Version != In.Definition->Version || Slots.FindRef(In.Slot) != In.Definition->SkillId || In.Definition->SkillId.IsNone())
	{
		return TEXT("InvalidRequest");
	}
	const auto* Previous = Running.Find(In.Slot);
	if (In.bInternal)
	{
		if (!Previous || Handle.Owner != Previous->Owner || Handle.ExecutionId != Previous->ExecutionId ||
			Handle.Version != Previous->Version || Handle.Generation <= 1 || Handle.Generation - 1 != Previous->Generation)
		{
			return TEXT("StaleAction");
		}
	}
	else if (Previous || Handle.Generation != 1) { return TEXT("AlreadyActive"); }

	// Control windows are owned by the host. Never pretend to execute gameplay tracks or hit callbacks.
	if (!Action->HitEvents.IsEmpty() || !Action->Motions.IsEmpty()) { return TEXT("UnsupportedGameplay"); }
	for (const auto& Clip : Action->Clips)
	{
		if (Clip.Track == TEXT("projectile") || Clip.Track == TEXT("event") || Clip.Track == TEXT("defense")) { return TEXT("UnsupportedGameplay"); }
	}
	bool bExecute = false;
	for (const auto& Handler : Action->Handlers)
	{
		if (Handler.Event != TEXT("Execute") || bExecute) { return TEXT("UnsupportedHandler"); }
		bExecute = true;
		for (const auto& Call : Handler.Calls)
		{
			const auto* Effect = Effects.Find(Call);
			if (!Effect || !*Effect) { return TEXT("MissingEffect"); }
			if (Dispatch)
			{
				Dispatch->Calls.Add(Call);
				Dispatch->Operations.Add(*Effect);
			}
		}
	}

	if (CanCommit)
	{
		const auto Policy = CanCommit;
		const FName Denial = Policy(In);
		if (!Denial.IsNone()) { return Denial; }
		if (!UE::DreamSkill::Minimal::CanServe(Authority.Get())) { return TEXT("Authority"); }
	}
	const int32 Cooldown = In.Definition->CooldownMs;
	if (NowMs < LastCommitMs || Cooldown < 0 || NowMs > MAX_int64 - Cooldown) { return TEXT("Clock"); }
	if (!In.bInternal && NowMs < Expiry.FindRef(In.Definition->SkillId)) { return TEXT("Cooldown"); }
	auto Accumulate = [&](const TMap<FName, float>& Costs)
	{
		for (const auto& Cost : Costs)
		{
			if (Cost.Key.IsNone() || !FMath::IsFinite(Cost.Value) || Cost.Value < 0.f) { return false; }
			if (Cost.Value == 0.f) { continue; }
			float& Total = Prices.FindOrAdd(Cost.Key);
			Total += Cost.Value;
			const float* Balance = Resources.Find(Cost.Key);
			if (!Balance || !FMath::IsFinite(*Balance) || !FMath::IsFinite(Total) || *Balance < Total) { return false; }
		}
		return true;
	};
	if ((!In.bInternal && !Accumulate(In.Definition->Cost)) || !Accumulate(Action->Cost)) { return TEXT("Cost"); }
	return NAME_None;
}

FName UDreamSkillMinimalBackend::Query(const FDreamSkillRequest& In) const
{
	if (bBusy) { return TEXT("Busy"); }
	TGuardValue<bool> Guard(bBusy, true);
	TMap<FName, float> Prices;
	return Check(In, Prices, nullptr);
}

FDreamSkillReply UDreamSkillMinimalBackend::Request(const FDreamSkillRequest& In)
{
	using E = EDreamSkillResult;
	auto Reject = [&](FName Reason) { return FDreamSkillReply{ Running.IsEmpty() ? E::RejectedStopped : E::RejectedAlive, Reason }; };
	if (bBusy) { return Reject(TEXT("Busy")); }
	if (In.Sequence <= LastSubmitted) { return Reject(TEXT("Duplicate")); }
	TGuardValue<bool> Guard(bBusy, true);
	TMap<FName, float> Prices;
	FDispatch Dispatch;
	const FName Reason = Check(In, Prices, &Dispatch);
	if (!Reason.IsNone()) { return Reject(Reason); }

	LastSubmitted = In.Sequence;
	LastCommitMs = NowMs;
	for (const auto& Charge : Prices) { Resources.FindChecked(Charge.Key) -= Charge.Value; }
	if (!In.bInternal && In.Definition->CooldownMs > 0) { Expiry.Add(In.Definition->SkillId, NowMs + In.Definition->CooldownMs); }

	const bool bInstant = In.Action()->bInstant;
	if (bInstant) { Running.Remove(In.Slot); }
	else { Running.Add(In.Slot, In.Handle); }
	// The component dispatches Execute synchronously after adopting the committed generation.
	Dispatch.Handle = In.Handle;
	Dispatch.RequestId = In.RequestId;
	Pending = MoveTemp(Dispatch);
	return { bInstant ? E::CommittedFinished : E::CommittedRunning, NAME_None };
}

UDreamSkillMinimalBackend::FExecutor UDreamSkillMinimalBackend::MakeExecutor()
{
	return [Weak = TWeakObjectPtr<UDreamSkillMinimalBackend>(this)](const FDreamSkillRequest& In, const TArray<FString>& Calls)
	{
		return Weak.IsValid() && Weak->ExecuteOnce(In, Calls);
	};
}

bool UDreamSkillMinimalBackend::ExecuteOnce(const FDreamSkillRequest& In, const TArray<FString>& Calls)
{
	if (bBusy || !UE::DreamSkill::Minimal::CanServe(Authority.Get()) || In.Sequence != LastSubmitted ||
		Pending.RequestId != In.RequestId || Pending.Handle != In.Handle || Calls.IsEmpty() || Calls != Pending.Calls) { return false; }
	TGuardValue<bool> Guard(bBusy, true);
	auto Operations = MoveTemp(Pending.Operations);
	Pending = {}; // Consume before the first callback, even if a later operation faults.
	for (auto& Operation : Operations)
	{
		if (!Authority.IsValid() || !Operation(In)) { return false; }
	}
	return true;
}

bool UDreamSkillMinimalBackend::IsLive(const FDreamSkillActionHandle& Handle) const
{
	return Authority.IsValid() && Running.FindKey(Handle) != nullptr;
}

void UDreamSkillMinimalBackend::Stop(const FDreamSkillActionHandle& Handle, bool bCancelled)
{
	if (Pending.Handle == Handle) { Pending = {}; }
	if (const auto* Key = Running.FindKey(Handle))
	{
		const FName Slot = *Key;
		Running.Remove(Slot);
	}
}
