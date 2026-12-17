// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UAnimationAsset;
class UAnimInstance;

/** Resolve already-loaded animations on the game thread. Does not load, retarget or edit assets. */
struct DREAMSKILLANIMATION_API FDreamSkillAnimResolver
{
	/** Asset keys are plain names or decoded .dam paths. AnimSet.Slot always uses the Blueprint
	 * group in the live anim instance's active set, or AnimSet when no binding exists.
	 * The caller retains the returned asset for the lifetime of the bound action. */
	static UAnimationAsset* Resolve(const FString& Source, UAnimInstance* Anim, FName Blueprint, UObject* AnimSet,
		const TMap<FString, UAnimationAsset*>& Assets, FString& Error);
};
