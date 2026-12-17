// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillGameplayAbility.h"
#include "DreamSkillGASBackend.h"

UDreamSkillGameplayAbility::UDreamSkillGameplayAbility()
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
	NetSecurityPolicy = EGameplayAbilityNetSecurityPolicy::ServerOnly;
	bRetriggerInstancedAbility = false;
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
	auto* Backend = Cast<UDreamSkillGASBackend>(GetSourceObject(Handle, Info));
	return Backend && Backend->Authorize(Handle)
		&& Super::CanActivateAbility(Handle, Info, SourceTags, TargetTags, RelevantTags);
}

bool UDreamSkillGameplayAbility::CommitCheck(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
	FGameplayAbilityActivationInfo Activation, FGameplayTagContainer* RelevantTags)
{
	if (!bInCommit || !IsActive() || !Super::CommitCheck(Handle, Info, Activation, RelevantTags)) { return false; }
	auto* Backend = Cast<UDreamSkillGASBackend>(GetSourceObject(Handle, Info));
	// Resource and cooldown effects are a single fallible operation. Only a successful
	// application may reach GAS's CommitExecute and AbilityCommittedCallbacks.
	return Backend && Backend->Commit(Handle);
}

void UDreamSkillGameplayAbility::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
	FGameplayAbilityActivationInfo Activation, const FGameplayEventData* Event)
{
	auto* Backend = Cast<UDreamSkillGASBackend>(GetSourceObject(Handle, Info));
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
