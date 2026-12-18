// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FRDGBuilder;
class FSceneView;
struct FPostProcessMaterialInputs;
struct FScreenPassTexture;

// XY = local viewport UV center, Z = radius / short edge, W = sampled strength.
struct FDreamSkillScreenPass
{
	FVector4f Radial = FVector4f(0.f, 0.f, 1.f, 0.f);
	FVector4f Distort = FVector4f(0.f, 0.f, 1.f, 0.f);
	FVector4f Keep = FVector4f(0.f, 0.f, 1.f, 0.f);
	FVector4f KeepTint = FVector4f(1.f, 1.f, 1.f, 0.f);
	FVector4f ImpactTint = FVector4f(1.f, 1.f, 1.f, 0.f);
	float Phase = 0.f;
};

DREAMSKILLSHADERS_API FScreenPassTexture AddDreamSkillScreenPass(FRDGBuilder& GraphBuilder, const FSceneView& View,
	const FPostProcessMaterialInputs& Inputs, const FDreamSkillScreenPass& Sample);
