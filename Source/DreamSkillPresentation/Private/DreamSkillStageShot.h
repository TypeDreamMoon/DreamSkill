// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FMinimalViewInfo;
class ACameraActor;
class UDataAsset;

/** One native director per participating world. No cross-world actor bindings. */
struct FDreamSkillStageShot
{
	~FDreamSkillStageShot();
	bool Start(AActor* Host, const UDataAsset* Asset, const TMap<FName, TWeakObjectPtr<AActor>>& Roles, bool bHostCamera);
	bool Advance(int32 TimeMs);
	bool Valid() const;
	bool Sample(const UDataAsset* Asset, FMinimalViewInfo& InOut) const;
	ACameraActor* Camera() const;
	void Stop();
private:
	TWeakObjectPtr<UActorComponent> Director;
	TWeakObjectPtr<ACameraActor> OwnedCamera;
	uint32 Number = 0;
};
