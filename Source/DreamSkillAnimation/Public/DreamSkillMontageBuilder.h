// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillAnimationTypes.h"

class UAnimationAsset;
class USkeleton;

struct DREAMSKILLANIMATION_API FDreamSkillMontageBuilder
{
	/** Bind a single layer on the game thread. Existing montages remain untouched.
	 * Sequence wrappers play one cycle. The playback owner controls looping.
	 * Start, end and named sync markers are absolute montage seconds. */
	static bool Build(const FDreamSkillAnimLayer& Layer, UAnimationAsset* Source, USkeleton* Skeleton,
		FDreamSkillBoundLayer& Out, FString& Error);
};
