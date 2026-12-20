// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Math/Vector.h"

class ADreamCourtFighter;
class UAnimInstance;
struct FAnimInstanceProxy;

namespace UE::GlassCourt
{
	FAnimInstanceProxy* CreatePoseProxy(UAnimInstance* Instance);

	/** World-space direction from the primary grip to the tip. Zero outside the authored beats. */
	FVector WeaponAxis(const ADreamCourtFighter& Fighter);
}
