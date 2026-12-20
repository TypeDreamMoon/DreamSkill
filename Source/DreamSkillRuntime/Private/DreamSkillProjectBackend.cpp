// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillProjectBackend.h"
#include "DreamSkillComponent.h"
#include "DreamSkillDefinition.h"
#include "GameFramework/Actor.h"

namespace UE::DreamSkill::ProjectBackend
{
	static bool CanServe(const AActor* Owner)
	{
		return IsValid(Owner) && !Owner->IsTemplate() && !Owner->IsActorBeingDestroyed() &&
			Owner->HasAuthority() && Owner->GetNetMode() != NM_Client;
	}
}

UDreamSkillProjectBackend* UDreamSkillProjectBackend::Create(UDreamSkillComponent& Host, FName Name, FDreamSkillProjectHooks Hooks)
{
	if (!IsInGameThread() || !IsValid(&Host) || !UDreamSkillSet::IsBackendName(Name) ||
		!Hooks.Validate || !Hooks.Commit || !Hooks.End) { return nullptr; }
	auto* Adapter = NewObject<UDreamSkillProjectBackend>(&Host);
	Adapter->BackendName = Name;
	Adapter->Policy = MoveTemp(Hooks);
	return Adapter;
}

bool UDreamSkillProjectBackend::Equip(AActor* Owner, const UDreamSkillSet& Set, FString& Error)
{
	Error.Reset();
	const auto* Host = Cast<UDreamSkillComponent>(GetOuter());
	if (bBusy || !Slots.IsEmpty() || !Policy.Validate || !IsValid(Host) || Host->GetOwner() != Owner ||
		!UE::DreamSkill::ProjectBackend::CanServe(Owner) || Kind() != Set.Backend)
	{
		Error = TEXT("Expected a fresh project backend for this authoritative host and set.");
		return false;
	}
	if (!Set.Validate(Error)) { return false; }
	Authority = Owner;
	for (const auto& Pair : Set.Skills) { Slots.Add(Pair.Key, Pair.Value->Definition.SkillId); }
	return true;
}

void UDreamSkillProjectBackend::Reset()
{
	if (bBusy) { return; }
	TGuardValue<bool> Guard(bBusy, true);
	Authority.Reset();
	Slots.Reset();
	auto Retired = MoveTemp(Running);
	for (const auto& Pair : Retired) { Policy.End(Pair.Value, true); }
	if (Policy.Reset) { Policy.Reset(); }
	Policy = {};
}

bool UDreamSkillProjectBackend::HasTag(FName Tag) const
{
	if (bBusy || !Policy.HasTag || !UE::DreamSkill::ProjectBackend::CanServe(Authority.Get())) { return false; }
	TGuardValue<bool> Guard(bBusy, true);
	return Policy.HasTag(Tag);
}

FName UDreamSkillProjectBackend::Check(const FDreamSkillRequest& In) const
{
	if (!UE::DreamSkill::ProjectBackend::CanServe(Authority.Get())) { return TEXT("Authority"); }
	const auto& Handle = In.Handle;
	if (!In.Action() || !In.RequestId.IsValid() || !Handle.Owner.IsValid() || !Handle.ExecutionId.IsValid() ||
		Handle.Version != In.Definition->Version || In.Definition->SkillId.IsNone() || Slots.FindRef(In.Slot) != In.Definition->SkillId)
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
	const FName Reason = Policy.Validate(In);
	if (!UE::DreamSkill::ProjectBackend::CanServe(Authority.Get())) { return TEXT("Authority"); }
	return Reason;
}

FName UDreamSkillProjectBackend::Query(const FDreamSkillRequest& In) const
{
	if (bBusy) { return TEXT("Busy"); }
	TGuardValue<bool> Guard(bBusy, true);
	return Check(In);
}

FDreamSkillReply UDreamSkillProjectBackend::Request(const FDreamSkillRequest& In)
{
	using E = EDreamSkillResult;
	auto Reject = [&](FName Reason) { return FDreamSkillReply{ Running.IsEmpty() ? E::RejectedStopped : E::RejectedAlive, Reason }; };
	if (bBusy) { return Reject(TEXT("Busy")); }
	if (In.Sequence <= LastSubmitted) { return Reject(TEXT("Duplicate")); }
	TGuardValue<bool> Guard(bBusy, true);
	LastSubmitted = In.Sequence;
	const FName Reason = Check(In);
	if (!Reason.IsNone()) { return Reject(Reason); }
	const FName Denial = Policy.Commit(In);
	if (!Denial.IsNone()) { return Reject(Denial); }

	// A rejected handoff leaves the previous generation untouched. Close it only after payment.
	if (In.bInternal)
	{
		const auto Previous = Running.FindAndRemoveChecked(In.Slot);
		Policy.End(Previous, false);
	}
	if (In.Action()->bInstant)
	{
		Policy.End(In.Handle, false);
		return { E::CommittedFinished, NAME_None };
	}
	Running.Add(In.Slot, In.Handle);
	return { E::CommittedRunning, NAME_None };
}

bool UDreamSkillProjectBackend::IsLive(const FDreamSkillActionHandle& Handle) const
{
	return Authority.IsValid() && Running.FindKey(Handle) != nullptr;
}

void UDreamSkillProjectBackend::Stop(const FDreamSkillActionHandle& Handle, bool bCancelled)
{
	if (bBusy) { return; }
	const auto* Key = Running.FindKey(Handle);
	if (!Key) { return; }
	TGuardValue<bool> Guard(bBusy, true);
	const auto Ended = Running.FindAndRemoveChecked(*Key);
	Policy.End(Ended, bCancelled);
}
