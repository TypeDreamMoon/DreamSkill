// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/** Current presentation resources, never authoritative gameplay state. */
struct FDreamSkillEffectStatus
{
	int32 TimeMs = INDEX_NONE;
	int32 Particles = 0;
	int32 Lights = 0;
	int32 Environment = 0;
	int32 MaterialSlots = 0;
	int32 Screen = 0;
	int32 Voices = 0;
	bool bRealm = false;
	bool bMuted = false;
	int32 Num() const { return Particles + Lights + Environment + MaterialSlots + Screen + Voices; }
};
