// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Abilities/GameplayAbility.h"
#include "DreamSkillGameplayAbility.generated.h"

class UDreamSkillGASBackend;

/** Authority-side ability granted once per equipped slot. Subclasses may add eligibility
 * and lifecycle logic. Keep the base activation path and use the backend's costs only. */
UCLASS()
class DREAMSKILLGAS_API UDreamSkillGameplayAbility : public UGameplayAbility
{
	GENERATED_BODY()

public:
	UDreamSkillGameplayAbility();

	/** Authority-only grant owner. Clients and retired grants return null. */
	UDreamSkillGASBackend* GetDreamSkillBackend() const;

	virtual bool CanActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
		const FGameplayTagContainer* SourceTags = nullptr, const FGameplayTagContainer* TargetTags = nullptr,
		FGameplayTagContainer* RelevantTags = nullptr) const override;

protected:
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
		FGameplayAbilityActivationInfo Activation, const FGameplayEventData* Event) override;

private:
	friend class UDreamSkillGASBackend;
	// The ability spec replicates, but its authority backend must never be serialized as a network object.
	TWeakObjectPtr<UDreamSkillGASBackend> GrantOwner;
	FGameplayAbilitySpecHandle BoundSpec;
	bool bHasLocalSource = false;
	static UDreamSkillGASBackend* OwnerOf(const FGameplayAbilitySpec* Spec);
	UDreamSkillGASBackend* ResolveGrant(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info) const;
	bool Compatible() const;
	void Finish(bool bCancelled);
	bool bInCommit = false;

	virtual bool CommitCheck(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
		FGameplayAbilityActivationInfo Activation, FGameplayTagContainer* RelevantTags) override final;
};
