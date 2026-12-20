// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeatures.h"

class UAbilitySystemComponent;
class UAnimInstance;
class UAnimMontage;
class UDreamSkillBackend;
class UGameplayAbility;

/** The animation module stores only weak object identities, never code owned by a removable adapter. */
struct FDreamSkillAbilityOwner
{
	TWeakObjectPtr<UObject> Component;
	TWeakObjectPtr<UObject> Ability;
};

/** Optional game-thread bridge for the existing ability-owned master montage API. */
struct IDreamSkillAbilityMontage : IModularFeature
{
	static FName FeatureName() { return TEXT("DreamSkillAbilityMontage"); }
	static IDreamSkillAbilityMontage* Find()
	{
		auto& Features = IModularFeatures::Get();
		return Features.IsModularFeatureAvailable(FeatureName())
			? &Features.GetModularFeature<IDreamSkillAbilityMontage>(FeatureName()) : nullptr;
	}

	virtual bool Resolve(UDreamSkillBackend& Backend, AActor* Actor, FName Slot,
		UAbilitySystemComponent*& ASC, UGameplayAbility*& Ability) const = 0;
	virtual bool Bind(UAnimInstance* Anim, UAbilitySystemComponent* ASC, UGameplayAbility* Ability,
		FDreamSkillAbilityOwner& Out) const = 0;
	virtual float Play(const FDreamSkillAbilityOwner& Owner, UAnimMontage* Asset, float Rate, float Position) const = 0;
	virtual bool Stop(const FDreamSkillAbilityOwner& Owner, UAnimInstance* Anim, UAnimMontage* Asset) const = 0;
};
