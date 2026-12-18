// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillEffects.h"

class AActor;
class USceneComponent;

/** Owns the transient lights and Niagara systems for one actor in one presentation world.
 * Supply the full selection each sample, after posing the actor and before capturing the view.
 * Stop before reusing the player for another action, even if the clips have identical IDs.
 */
class DREAMSKILLPRESENTATION_API FDreamSkillSceneFX
{
public:
	FDreamSkillSceneFX() = default;
	~FDreamSkillSceneFX();
	FDreamSkillSceneFX(const FDreamSkillSceneFX&) = delete;
	FDreamSkillSceneFX& operator=(const FDreamSkillSceneFX&) = delete;

	void Apply(AActor* Actor, const TArray<FDreamSkillEffect>& Effects, int32 TimeMs,
		const TMap<FName, TObjectPtr<UObject>>& Assets);
	void Stop();

	int32 Num() const;
	int32 Lights() const;
	/** Number of Niagara components, independent of the live particle count inside each emitter. */
	int32 Particles() const;

private:
	TMap<FName, TWeakObjectPtr<USceneComponent>> Active;
};
