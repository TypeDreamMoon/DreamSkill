// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class AActor;
class UDataAsset;
class UPoseableMeshComponent;
class UTextureRenderTarget2D;
struct FDreamSkillEffect;
struct FDreamSkillEffectStatus;
struct FMinimalViewInfo;

/** An explicit scene capture in a world without a local player. One instance per world. */
class DREAMSKILLPRESENTATION_API FDreamSkillSandboxDirector
{
public:
	FDreamSkillSandboxDirector();
	~FDreamSkillSandboxDirector();

	bool Start(AActor* Host, UDataAsset* Stage, const TMap<FName, TWeakObjectPtr<AActor>>& Roles);
	bool Camera(int32 Ms, FVector AnchorOffset, FMinimalViewInfo& InOut);
	/** The caller selects the current layer and supplies a writable body only for the visual proxy. */
	void Capture(AActor* Host, UPoseableMeshComponent* Proxy, UTextureRenderTarget2D* Output,
		const TArray<FDreamSkillEffect>& Selection, int32 Ms, const TMap<FName, TObjectPtr<UObject>>& Assets,
		FMinimalViewInfo& InOut, FDreamSkillEffectStatus& Status);
	void Stop();

private:
	struct FImpl;
	TUniquePtr<FImpl> Impl;
};
