// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Abilities/GameplayAbility.h"
#include "DreamSkillGameplayAbility.generated.h"

/** Authority-side ability granted once per equipped slot. Subclasses may add eligibility
 * and lifecycle logic. Keep the base activation path and use the backend's costs only. */
UCLASS()
class DREAMSKILLGAS_API UDreamSkillGameplayAbility : public UGameplayAbility
{
	GENERATED_BODY()

public:
	UDreamSkillGameplayAbility();

	virtual bool CanActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
		const FGameplayTagContainer* SourceTags = nullptr, const FGameplayTagContainer* TargetTags = nullptr,
		FGameplayTagContainer* RelevantTags = nullptr) const override;

protected:
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
		FGameplayAbilityActivationInfo Activation, const FGameplayEventData* Event) override;

private:
	friend class UDreamSkillGASBackend;
	bool Compatible() const;
	void Finish(bool bCancelled);
	bool bInCommit = false;

	virtual bool CommitCheck(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,
		FGameplayAbilityActivationInfo Activation, FGameplayTagContainer* RelevantTags) override final;
};
