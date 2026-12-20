// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AttributeSet.h"
#include "GameplayEffect.h"
#include "DreamSkillGASCosts.generated.h"

class UAbilitySystemComponent;
struct FDreamSkillRequest;

/** One non-stacking duration effect per cast. The ASC owns its lifetime independently of equipment. */
UCLASS(NotBlueprintable)
class DREAMSKILLGAS_API UDreamSkillCooldownEffect final : public UGameplayEffect
{
	GENERATED_BODY()

public:
	UDreamSkillCooldownEffect(const FObjectInitializer& ObjectInitializer);
};

struct DREAMSKILLGAS_API FDreamSkillGASCosts
{
	/** Multiple resource names may resolve to the same attribute. */
	TMap<FName, FGameplayAttribute> Attributes;

	/** Read-only. NAME_None means eligible. Internal transitions owe only the next action's cost. */
	FName Check(UAbilitySystemComponent& ASC, const FDreamSkillRequest& Request) const;

	/** Recheck and spend on authority, once per request accepted by the backend. Game thread only. */
	FName Commit(UAbilitySystemComponent& ASC, const FDreamSkillRequest& Request) const;

	/** Seconds left on this ASC for the skill across all slots and revisions. */
	float Remaining(UAbilitySystemComponent& ASC, FName SkillId) const;
};
