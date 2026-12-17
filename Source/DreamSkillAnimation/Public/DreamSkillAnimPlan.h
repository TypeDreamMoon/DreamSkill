// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillAnimationTypes.h"

/** Resolve compiled play instructions and logical channels without loading assets or starting playback. */
struct DREAMSKILLANIMATION_API FDreamSkillAnimPlan
{
	/** On success, layers are ordered by start time and all end times are exclusive.
	 * A master owns the full action. With no master, the caller supplies action time.
	 * Failure leaves Out unchanged and describes the offending clip in Error. */
	static bool Build(const UDreamSkillSet& Set, const FDreamSkillAction& Action,
		FDreamSkillAnimPlanData& Out, FString& Error);
};
