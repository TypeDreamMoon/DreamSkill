// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillGameplayAbility.h"
#include "DreamSkillGASBackend.h"
#include "AbilitySystemComponent.h"

UDreamSkillGameplayAbility::UDreamSkillGameplayAbility()
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
	NetSecurityPolicy = EGameplayAbilityNetSecurityPolicy::ServerOnly;
	bRetriggerInstancedAbility = false;
}

UDreamSkillGASBackend* UDreamSkillGameplayAbility::GetDreamSkillBackend() const
{
	auto* Backend = GrantOwner.Get();
	const auto* Spec = Backend && Backend->ASC.IsValid() ? Backend->ASC->FindAbilitySpecFromHandle(BoundSpec) : nullptr;
	return Spec && Spec->GetPrimaryInstance() == this && OwnerOf(Spec) == Backend ? Backend : nullptr;
}

UDreamSkillGASBackend* UDreamSkillGameplayAbility::OwnerOf(const FGameplayAbilitySpec* Spec)
{
	if (!Spec || Spec->PendingRemove) { return nullptr; }
	const auto* Instance = Cast<UDreamSkillGameplayAbility>(Spec->GetPrimaryInstance());
	if (!IsValid(Instance) || Instance->BoundSpec != Spec->Handle) { return nullptr; }
	auto* Backend = Instance->GrantOwner.Get();
	if (!Backend || (Instance->bHasLocalSource ? Spec->SourceObject.Get() != Backend : !Spec->SourceObject.IsExplicitlyNull()))
	{
		return nullptr;
	}
	return Backend;
}

UDreamSkillGASBackend* UDreamSkillGameplayAbility::ResolveGrant(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info) const
{
	auto* ASC = Info ? Info->AbilitySystemComponent.Get() : nullptr;
	const auto* Spec = ASC ? ASC->FindAbilitySpecFromHandle(Handle) : nullptr;
	auto* Backend = OwnerOf(Spec);
	if (!Backend || Backend->ASC.Get() != ASC || (!IsTemplate() && Spec->GetPrimaryInstance() != this)) { return nullptr; }
	return Backend;
}

bool UDreamSkillGameplayAbility::Compatible() const
{
	// PreActivate applies cancellation tags before CommitAbility. Such a class could
	// destroy the old execution even when the new one fails its final cost check.
	return GetInstancingPolicy() == EGameplayAbilityInstancingPolicy::InstancedPerActor
		&& GetNetExecutionPolicy() == EGameplayAbilityNetExecutionPolicy::ServerOnly
		&& !bRetriggerInstancedAbility && CancelAbilitiesWithTag.IsEmpty() && AbilityTriggers.IsEmpty()
		&& !GetCostGameplayEffect() && !GetCooldownGameplayEffect();
}

bool UDreamSkillGameplayAbility::CanActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
	const FGameplayTagContainer* SourceTags, const FGameplayTagContainer* TargetTags, FGameplayTagContainer* RelevantTags) const
{
	auto* Backend = ResolveGrant(Handle, Info);
	return Backend && Backend->Authorize(Handle)
		&& Super::CanActivateAbility(Handle, Info, SourceTags, TargetTags, RelevantTags);
}

bool UDreamSkillGameplayAbility::CommitCheck(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
	FGameplayAbilityActivationInfo Activation, FGameplayTagContainer* RelevantTags)
{
	if (!bInCommit || !IsActive() || !Super::CommitCheck(Handle, Info, Activation, RelevantTags)) { return false; }
	auto* Backend = ResolveGrant(Handle, Info);
	// Resource and cooldown effects are a single fallible operation. Only a successful
	// application may reach GAS's CommitExecute and AbilityCommittedCallbacks.
	return Backend && Backend->Commit(Handle);
}

void UDreamSkillGameplayAbility::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
	FGameplayAbilityActivationInfo Activation, const FGameplayEventData* Event)
{
	auto* Backend = ResolveGrant(Handle, Info);
	const bool bInstant = Backend && Backend->IsInstant(Handle);
	bool bCommitted = false;
	if (Backend && !bInCommit)
	{
		TGuardValue<bool> Guard(bInCommit, true);
		bCommitted = Super::CommitAbility(Handle, Info, Activation);
	}
	if (IsActive() && (!bCommitted || bInstant))
	{
		EndAbility(Handle, Info, Activation, true, !bCommitted);
	}
}

void UDreamSkillGameplayAbility::Finish(bool bCancelled)
{
	if (IsActive() && bCancelled && CanBeCanceled())
	{
		CancelAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), GetCurrentActivationInfoRef(), true);
	}
	else if (IsActive())
	{
		EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), GetCurrentActivationInfoRef(), true, bCancelled);
	}
}
