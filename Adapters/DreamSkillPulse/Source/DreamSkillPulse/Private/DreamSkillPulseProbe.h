// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FDreamSkillTrackContext;
namespace UE::DreamSkill::Pulse
{
	void EnableProbe();
	void DisableProbe();
	void Observe(FName Phase, const FDreamSkillTrackContext& Context);
}
