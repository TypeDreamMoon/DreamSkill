// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCameraRig.h"
#include "Camera/CameraTypes.h"

/** Stateless sampling in absolute action milliseconds. Curves, previews, runtime and baking share this path. */
struct DREAMSKILLPRESENTATION_API FDreamSkillCameraSampler
{
	/** Local channels before pivot rotation, tracking and camera-space shake. The left key owns the segment. */
	static bool Interpolate(const FDreamSkillCameraRig& Rig, int32 TimeMs, FDreamSkillCameraKey& Out);

	/** Positions are centimetres, independent of actor scale. Target is required only for LookAt.
	 * Out is the base POV and retains unrelated view settings. On failure it is unchanged. */
	static bool Sample(const FDreamSkillCameraRig& Rig, int32 TimeMs, const FTransform& Anchor,
		const FTransform* Target, FMinimalViewInfo& Out);
};
