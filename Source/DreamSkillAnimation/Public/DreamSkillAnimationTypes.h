// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillExecution.h"
#include "Animation/AnimMontage.h"
#include "UObject/StrongObjectPtr.h"

enum class EDreamSkillSync : uint8 { Master, Normalized, Independent };

struct DREAMSKILLANIMATION_API FDreamSkillAnimLayer
{
	FName Channel, Slot, Group, Mask, Section;
	FString Source;
	EDreamSkillSync Sync = EDreamSkillSync::Independent;
	int32 StartMs = 0, EndMs = 0;
	bool bLoop = false, bAdditive = false, bExclusive = false;
	FGuid ClipId;
};

struct DREAMSKILLANIMATION_API FDreamSkillAnimPlanData
{
	int32 DurationMs = 0;
	TArray<FDreamSkillAnimLayer> Layers;
};

struct DREAMSKILLANIMATION_API FDreamSkillBoundLayer
{
	FDreamSkillAnimLayer Layer;
	TStrongObjectPtr<UAnimMontage> Montage;
	float StartSeconds = 0.f, EndSeconds = 0.f;
	TMap<FName, float> Markers;
};

struct DREAMSKILLANIMATION_API FDreamSkillPlayback
{
	int32 DurationMs = 0;
	TArray<FDreamSkillBoundLayer> Layers;
};

struct DREAMSKILLANIMATION_API FDreamSkillLayerSample
{
	FName Channel;
	int32 InstanceId = INDEX_NONE;
	float Position = 0.f, Phase = 0.f, Weight = 0.f;
};
