// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UDreamSkillPresentationComponent;
struct FDreamSkillAction;

namespace UE::DreamSkill::Tests::Starfall
{
	bool WriteScore(const UDreamSkillPresentationComponent& Show, const FDreamSkillAction& Action, const FString& Filename);
	bool BindEffects(UDreamSkillPresentationComponent& Show, FString& Error);
}
