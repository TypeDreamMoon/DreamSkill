// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillGASBackend.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"

#if WITH_EDITOR
void UDreamSkillGASBackend::DebugValues(TMap<FName, float>& Resources, TArray<FName>& Tags) const
{
	if (const auto* System = ASC.Get())
	{
		FGameplayTagContainer Owned;
		System->GetOwnedGameplayTags(Owned);
		for (const auto& Tag : Owned) { Tags.Add(Tag.GetTagName()); }
		for (const auto& Pair : Costs.Attributes)
		{
			if (Pair.Value.IsValid() && System->HasAttributeSetForAttribute(Pair.Value))
			{
				Resources.Add(Pair.Key, System->GetNumericAttribute(Pair.Value));
			}
		}
	}
}
#endif

// Scoped to one synchronous Request. GAS can finish or reject inside TryActivateAbility,
// so neither its return value nor a final Spec.IsActive() determines commitment.
struct UDreamSkillGASBackend::FAttempt
{
	FDreamSkillRequest Data;
	FGameplayAbilitySpecHandle Spec;
	FName Reason;
	bool bAuthorized = false;
	bool bTriedCommit = false;
	bool bCommitted = false;
	bool bEnded = false;
	bool bCancelled = false;
	bool bAborted = false;
};

FGameplayAbilitySpecHandle UDreamSkillGASBackend::FindSpec(FName Slot) const
{
	const FGrant* Grant = Grants.Find(Slot);
	return Grant ? Grant->Spec : FGameplayAbilitySpecHandle();
}

bool UDreamSkillGASBackend::Equip(AActor* Owner, const UDreamSkillSet& Set, FString& Error)
{
	Error.Reset();
	if (bBusy || Checking.IsValid() || ASC.IsValid() || !Grants.IsEmpty() || !IsValid(Owner) || !Owner->HasAuthority())
	{
		Error = TEXT("Expected a free GAS backend on an authoritative actor.");
		return false;
	}
	auto* Component = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Owner);
	if (!IsValid(Component) || (Component->GetAvatarActor() && Component->GetAvatarActor() != Owner))
	{
		Error = TEXT("The owner needs an ability system with a matching avatar.");
		return false;
	}
	if (!Set.Validate(Error)) { return false; }

	TMap<FName, TSubclassOf<UDreamSkillGameplayAbility>> Classes;
	for (const auto& Pair : Set.Skills)
	{
		const FName Symbol = Pair.Value->Definition.Ability;
		const auto* Custom = Abilities.Find(Symbol);
		UClass* Type = Custom ? Custom->Get() : nullptr;
		if (!Custom && (Symbol.IsNone() || Symbol == TEXT("GA_DreamSkill") || Symbol == TEXT("GA_DreamPassive") || Symbol == TEXT("GA_BossPhase")))
		{
			Type = UDreamSkillGameplayAbility::StaticClass();
		}
		if (!Type || Type->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
			|| !Type->GetDefaultObject<UDreamSkillGameplayAbility>()->Compatible())
		{
			Error = FString::Printf(TEXT("Missing or incompatible GAS ability '%s' in slot '%s'."), *Symbol.ToString(), *Pair.Key.ToString());
			return false;
		}
		Classes.Add(Pair.Key, Type);
	}

	bBusy = true;
	ON_SCOPE_EXIT { LeaveOperation(); };
	if (!Component->GetAvatarActor())
	{
		if (Component->GetOwnerActor() && Component->GetOwnerActor() != Owner)
		{
			Error = TEXT("Cannot replace another ability owner.");
			return false;
		}
		Component->InitAbilityActorInfo(Owner, Owner);
	}
	if (bResetQueued || !Component->IsOwnerActorAuthoritative() || !Component->AbilityActorInfo.IsValid()
		|| Component->AbilityActorInfo->AvatarActor.Get() != Owner)
	{
		Error = TEXT("Invalid or interrupted GAS initialization.");
		return false;
	}

	ASC = Component;
	Avatar = Owner;
	EndedDelegate = Component->OnAbilityEnded.AddUObject(this, &UDreamSkillGASBackend::Ended);
	for (const auto& Pair : Classes)
	{
		const auto& Def = Set.Skills.FindChecked(Pair.Key)->Definition;
		FGrant& Grant = Grants.Add(Pair.Key);
		Grant.Skill = Def.SkillId;
		Grant.Ability = Def.Ability;
		// SourceObject is replicated with the spec. Keep the legacy local source only on
		// stand-alone hosts. The server resolves grants through the per-actor instance.
		auto* Source = Owner->GetNetMode() == NM_Standalone ? this : nullptr;
		Grant.Spec = Component->GiveAbility(FGameplayAbilitySpec(Pair.Value, 1, INDEX_NONE, Source));
		const auto* Spec = Component->FindAbilitySpecFromHandle(Grant.Spec);
		auto* Instance = Spec ? Cast<UDreamSkillGameplayAbility>(Spec->GetPrimaryInstance()) : nullptr;
		if (bResetQueued || !IsValid(Instance) || Spec->PendingRemove || Spec->SourceObject.Get() != Source || Instance->GrantOwner.IsValid())
		{
			// This also retracts grants queued by an existing GAS ability-list scope lock.
			bResetQueued = true;
			Error = FString::Printf(TEXT("Cannot grant GAS slot '%s'."), *Pair.Key.ToString());
			return false;
		}
		Instance->GrantOwner = this;
		Instance->BoundSpec = Grant.Spec;
		Instance->bHasLocalSource = Source != nullptr;
	}
	return true;
}

void UDreamSkillGASBackend::LeaveOperation()
{
	bBusy = false;
	if (bResetQueued) { Reset(); }
}

void UDreamSkillGASBackend::Reset()
{
	if (bBusy)
	{
		bResetQueued = true;
		return;
	}
	TGuardValue<bool> Guard(bBusy, true);
	auto* Component = ASC.Get();
	ASC.Reset();
	Avatar.Reset();
	Running.Reset();
	// Keep the submission watermark across re-equips of this backend.
	auto Owned = MoveTemp(Grants);
	if (Component)
	{
		Component->OnAbilityEnded.Remove(EndedDelegate);
		EndedDelegate.Reset();
		for (const auto& Pair : Owned)
		{
			const auto Handle = Pair.Value.Spec;
			if (!Handle.IsValid()) { continue; }
			if (const auto* Spec = Component->FindAbilitySpecFromHandle(Handle))
			{
				auto* Instance = Cast<UDreamSkillGameplayAbility>(Spec->GetPrimaryInstance());
				if (Instance && Instance->GrantOwner.Get() == this)
				{
					Instance->GrantOwner.Reset();
					Instance->BoundSpec = {};
				}
			}
			Component->CancelAbilityHandle(Handle);
			Component->ClearAbility(Handle);
		}
	}
	bResetQueued = false;
}

bool UDreamSkillGASBackend::HasTag(FName Tag) const
{
	const FGameplayTag Key = FGameplayTag::RequestGameplayTag(Tag, false);
	return Key.IsValid() && ASC.IsValid() && ASC->HasMatchingGameplayTag(Key);
}

bool UDreamSkillGASBackend::IsLive(const FDreamSkillActionHandle& Handle) const
{
	const auto* Id = Running.FindKey(Handle);
	const auto* Spec = Id && ASC.IsValid() ? ASC->FindAbilitySpecFromHandle(*Id) : nullptr;
	return UDreamSkillGameplayAbility::OwnerOf(Spec) == this && Spec->IsActive();
}

FName UDreamSkillGASBackend::CheckRequest(const FDreamSkillRequest& In) const
{
	const auto* Component = ASC.Get();
	const FGrant* Grant = Grants.Find(In.Slot);
	const auto& H = In.Handle;
	if (!Component || !Avatar.IsValid() || Component->GetAvatarActor() != Avatar.Get() || !Component->IsOwnerActorAuthoritative())
	{
		return TEXT("Authority");
	}
	if (!Grant || !In.RequestId.IsValid() || !H.Owner.IsValid() || !H.ExecutionId.IsValid() || !In.Action()
		|| H.Version != In.Definition->Version || Grant->Skill != In.Definition->SkillId || Grant->Ability != In.Definition->Ability)
	{
		return TEXT("InvalidRequest");
	}
	const auto* Spec = Component->FindAbilitySpecFromHandle(Grant->Spec);
	if (UDreamSkillGameplayAbility::OwnerOf(Spec) != this) { return TEXT("MissingSpec"); }
	if (In.bInternal)
	{
		const auto* Previous = Running.Find(Grant->Spec);
		if (!Previous || !Spec->IsActive() || Previous->Owner != H.Owner || Previous->ExecutionId != H.ExecutionId
			|| Previous->Version != H.Version || H.Generation <= 1 || Previous->Generation != H.Generation - 1)
		{
			return TEXT("StaleAction");
		}
	}
	else if (H.Generation != 1 || Spec->IsActive() || Running.Contains(Grant->Spec))
	{
		return TEXT("AlreadyActive");
	}
	return Costs.Check(*ASC.Get(), In);
}

FName UDreamSkillGASBackend::Query(const FDreamSkillRequest& In) const
{
	if (bBusy || Checking.IsValid()) { return TEXT("Busy"); }
	const FName Reason = CheckRequest(In);
	if (!Reason.IsNone() || In.bInternal) { return Reason; }
	const auto Id = FindSpec(In.Slot);
	const auto* Spec = ASC->FindAbilitySpecFromHandle(Id);
	const auto* Ability = Spec ? Spec->GetPrimaryInstance() : nullptr;
	TGuardValue<FGameplayAbilitySpecHandle> Guard(Checking, Id);
	if (!Ability || !Ability->CanActivateAbility(Id, ASC->AbilityActorInfo.Get())) { return TEXT("Blocked"); }
	return NAME_None;
}

bool UDreamSkillGASBackend::Authorize(FGameplayAbilitySpecHandle Spec)
{
	if (Checking.IsValid() && Checking == Spec) { return true; }
	if (!Attempt || bResetQueued || Attempt->Spec != Spec || Attempt->bAuthorized || Attempt->bAborted) { return false; }
	Attempt->bAuthorized = true;
	return true;
}

bool UDreamSkillGASBackend::Commit(FGameplayAbilitySpecHandle Spec)
{
	if (!Attempt || (!Attempt->Data.bInternal && !Attempt->bAuthorized) || Attempt->Spec != Spec || Attempt->bTriedCommit || Attempt->bAborted || bResetQueued
		|| !ASC.IsValid() || ASC->GetAvatarActor() != Avatar.Get()) { return false; }
	const auto* Current = ASC->FindAbilitySpecFromHandle(Spec);
	if (UDreamSkillGameplayAbility::OwnerOf(Current) != this || !Current->IsActive()) { return false; }
	Attempt->bTriedCommit = true;
	// A tag can be granted from an ASC activation callback after Query, before payment.
	const auto& Def = *Attempt->Data.Definition;
	for (const FName Tag : Def.BlockedTagNames)
	{
		if (HasTag(Tag)) { Attempt->Reason = TEXT("Blocked"); return false; }
	}
	if (ASC->HasAnyMatchingGameplayTags(Def.BlockedTags))
	{
		Attempt->Reason = TEXT("Blocked");
		return false;
	}
	Attempt->Reason = Costs.Commit(*ASC.Get(), Attempt->Data);
	Attempt->bCommitted = Attempt->Reason.IsNone();
	return Attempt->bCommitted;
}

bool UDreamSkillGASBackend::IsInstant(FGameplayAbilitySpecHandle Spec) const
{
	return Attempt && Attempt->Spec == Spec && Attempt->Data.Action()->bInstant;
}

void UDreamSkillGASBackend::Ended(const FAbilityEndedData& Data)
{
	if (Attempt && Attempt->Spec == Data.AbilitySpecHandle)
	{
		Attempt->bEnded = true;
		Attempt->bCancelled = Data.bWasCancelled;
	}
	FDreamSkillActionHandle Handle;
	if (Running.RemoveAndCopyValue(Data.AbilitySpecHandle, Handle))
	{
		OnEnded.ExecuteIfBound(Handle, Data.bWasCancelled);
	}
}

FDreamSkillReply UDreamSkillGASBackend::Rejected(FName Reason) const
{
	for (const auto& Pair : Running)
	{
		if (IsLive(Pair.Value)) { return { EDreamSkillResult::RejectedAlive, Reason }; }
	}
	return { EDreamSkillResult::RejectedStopped, Reason };
}

FDreamSkillReply UDreamSkillGASBackend::Request(const FDreamSkillRequest& In)
{
	if (bBusy || Checking.IsValid()) { return Rejected(TEXT("Busy")); }
	if (In.Sequence <= LastSubmitted) { return Rejected(TEXT("Duplicate")); }
	bBusy = true;
	ON_SCOPE_EXIT { LeaveOperation(); };
	FAttempt Local;
	Local.Data = In;
	const FName Reason = CheckRequest(Local.Data);
	if (!Reason.IsNone()) { return Rejected(Reason); }
	LastSubmitted = Local.Data.Sequence;
	Local.Spec = FindSpec(Local.Data.Slot);
	TGuardValue<FAttempt*> Guard(Attempt, &Local);
	const bool bInternal = Local.Data.bInternal;
	const bool bInstant = Local.Data.Action()->bInstant;
	if (bInternal)
	{
		// The original GA remains active. Only the incoming action's extra charges apply.
		Commit(Local.Spec);
	}
	else
	{
		ASC->TryActivateAbility(Local.Spec, false);
	}

	// Reacquire after every call that can dispatch a delegate. Never retain an ASC spec
	// pointer across activation, effect application or an end callback.
	const auto* Spec = ASC.IsValid() ? ASC->FindAbilitySpecFromHandle(Local.Spec) : nullptr;
	auto* Ability = Spec && Spec->IsActive() ? Cast<UDreamSkillGameplayAbility>(Spec->GetPrimaryInstance()) : nullptr;
	if (!Local.bCommitted)
	{
		if (!bInternal && Ability) { Ability->Finish(true); }
		return Rejected(Local.Reason.IsNone() ? FName(TEXT("ActivationRejected")) : Local.Reason);
	}
	if (Local.bAborted || bResetQueued || Local.bCancelled || !Spec || Spec->PendingRemove
		|| (!Ability && !(bInstant && Local.bEnded)))
	{
		Running.Remove(Local.Spec);
		if (Ability) { Ability->Finish(true); }
		return { EDreamSkillResult::Faulted, TEXT("InterruptedAfterCommit") };
	}
	if (bInstant)
	{
		Running.Remove(Local.Spec);
		if (Ability) { Ability->Finish(false); }
		return { EDreamSkillResult::CommittedFinished, NAME_None };
	}
	Running.Add(Local.Spec, Local.Data.Handle);
	return { EDreamSkillResult::CommittedRunning, NAME_None };
}

void UDreamSkillGASBackend::Stop(const FDreamSkillActionHandle& Handle, bool bCancelled)
{
	const auto* Found = Running.FindKey(Handle);
	if (!Found) { return; }
	const auto Id = *Found;
	Running.Remove(Id);
	const bool bOuter = !bBusy;
	bBusy = true;
	ON_SCOPE_EXIT { if (bOuter) { LeaveOperation(); } };
	const auto* Spec = ASC.IsValid() ? ASC->FindAbilitySpecFromHandle(Id) : nullptr;
	if (Spec && Spec->IsActive())
	{
		if (auto* Ability = Cast<UDreamSkillGameplayAbility>(Spec->GetPrimaryInstance()))
		{
			Ability->Finish(bCancelled);
		}
	}
}

void UDreamSkillGASBackend::Abort(const FGuid& RequestId)
{
	if (Attempt && Attempt->Data.RequestId == RequestId) { Attempt->bAborted = true; }
}
