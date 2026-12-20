// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UDreamSkillPresentationComponent;
class UDreamSkillSet;
struct FDreamSkillAction;

namespace UE::DreamSkill::Tests::Starfall
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
	DREAMSKILLTESTS_API UDreamSkillSet* LoadWireSet(FString& Error);
#endif
	DREAMSKILLTESTS_API bool WriteScore(const UDreamSkillPresentationComponent& Show, const FDreamSkillAction& Action, const FString& Filename);
	DREAMSKILLTESTS_API bool BindEffects(UDreamSkillPresentationComponent& Show, FString& Error);
}
