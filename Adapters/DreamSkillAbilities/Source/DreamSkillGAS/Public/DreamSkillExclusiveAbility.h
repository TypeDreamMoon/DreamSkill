// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillGameplayAbility.h"
#include "DreamSkillExclusiveAbility.generated.h"

/** Opt-in class for mutually exclusive casts. Internal action changes retain the active spec. */
UCLASS()
class DREAMSKILLGAS_API UDreamSkillExclusiveAbility : public UDreamSkillGameplayAbility
{
	GENERATED_BODY()

public:
	UDreamSkillExclusiveAbility();
};
