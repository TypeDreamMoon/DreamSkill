// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class APlayerController;
class FDreamSkillScreenExtension;
class UTextureRenderTarget2D;
class UWorld;
struct FDreamSkillEffect;

// One instance per viewer and layer. A realm needs its confirmed output to identify its capture.
class FDreamSkillScreenFX
{
public:
	FDreamSkillScreenFX() = default;
	~FDreamSkillScreenFX();
	FDreamSkillScreenFX(const FDreamSkillScreenFX&) = delete;
	FDreamSkillScreenFX& operator=(const FDreamSkillScreenFX&) = delete;

	void Apply(UWorld* World, APlayerController* Viewer, bool bRealm, const TArray<FDreamSkillEffect>& Effects,
		int32 TimeMs, UTextureRenderTarget2D* RealmOutput = nullptr);
	void Capture(UWorld* World, UTextureRenderTarget2D* Output, const TArray<FDreamSkillEffect>& Effects, int32 TimeMs);
	void Stop();
	int32 Num() const { return Count; }

private:
	void Update(UWorld* World, APlayerController* Viewer, UTextureRenderTarget2D* Output,
		const TArray<FDreamSkillEffect>& Effects, int32 TimeMs);
	TSharedPtr<FDreamSkillScreenExtension, ESPMode::ThreadSafe> Extension;
	int32 Count = 0;
};
