// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CollisionQueryParams.h"
#include "DreamSkillDefinition.h"

class AActor;

/** World-space sample. Shape sizes are already in centimeters, independent of socket scale. */
struct DREAMSKILLCOMBAT_API FDreamSkillHitPose
{
	FTransform Origin = FTransform::Identity;
	FVector From = FVector::ZeroVector;
	FVector To = FVector::ZeroVector;
};

struct DREAMSKILLCOMBAT_API FDreamSkillContact
{
	TWeakObjectPtr<AActor> Target;
	/** Sweep impact, or a representative point for overlaps without a unique impact. */
	FVector Point = FVector::ZeroVector;
	/** Fraction from Previous to Current. Instantaneous queries report 1. */
	double Fraction = 1.;
};

struct DREAMSKILLCOMBAT_API FDreamSkillCollision
{
	/** Query the caster's world and return the earliest contact per actor in time order.
	 * Only SocketSweep uses Previous. The closing sweep excludes contacts at Fraction == 1.
	 * A translating blade sweeps as a capsule. Changing spans use sphere paths spaced at
	 * most one radius apart along the blade, so grazing contacts between paths can be missed. */
	static bool Query(AActor* Caster, const FDreamSkillHitDefinition& Hit, const FDreamSkillHitPose& Current,
		const FDreamSkillHitPose* Previous, bool bClosing, const FCollisionObjectQueryParams& Objects,
		TArray<FDreamSkillContact>& Out, FString& Error);
};
