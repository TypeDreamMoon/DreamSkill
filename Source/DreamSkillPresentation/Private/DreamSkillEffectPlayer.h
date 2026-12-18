// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillAudioFX.h"
#include "DreamSkillEffectStatus.h"
#include "DreamSkillMaterialFX.h"
#include "DreamSkillSceneFX.h"
#include "DreamSkillScreenFX.h"

class UDreamSkillPresentationComponent;
struct FMinimalViewInfo;

class FDreamSkillBattlefieldFX
{
public:
	void Apply(const TArray<FDreamSkillEffect>& Clips, int32 Ms, bool bBudget,
		const TMap<FName, AActor*>& Actors, const TMap<FName, TObjectPtr<UObject>>& Assets);
	void Count(FDreamSkillEffectStatus& Status) const;
	void Stop();

private:
	TMap<TWeakObjectPtr<AActor>, TSharedPtr<FDreamSkillSceneFX>> Active;
	bool bClosed = false, bBusy = false;
};

class FDreamSkillEffectPlayer
{
public:
	FDreamSkillEffectPlayer(UDreamSkillPresentationComponent* Component, APlayerController* Local,
		TSharedRef<const TArray<FDreamSkillEffect>> Tracks, bool bLow);
	void BeforeCapture(AActor* Proxy, UTextureRenderTarget2D* Output, int32 Ms, FMinimalViewInfo& POV);
	void LeaveRealm();
	bool WasShowingRealm() const { return bLastShown; }
	void Sample(int32 Ms, bool bShown, const FDreamSkillMix& Mix);
	void Stop();
	FDreamSkillEffectStatus Status() const;
private:
	TWeakObjectPtr<UDreamSkillPresentationComponent> Owner;
	TWeakObjectPtr<APlayerController> Viewer;
	TSharedRef<const TArray<FDreamSkillEffect>> Clips;
	FDreamSkillAudioFX Audio;
	FDreamSkillSceneFX Scene;
	FDreamSkillMaterialFX Material;
	FDreamSkillScreenFX Screen;
	int32 Time = INDEX_NONE;
	int32 Grades = 0;
	bool bBudget, bRealm = false, bLastShown = false, bMuted = false, bClosed = false, bBusy = false;
	bool Active(const FDreamSkillEffect& Clip, int32 Ms, bool bInside) const;
	void Clear();
};
