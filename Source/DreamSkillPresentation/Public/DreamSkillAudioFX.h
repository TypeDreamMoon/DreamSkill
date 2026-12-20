// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class APlayerController;
class UAudioComponent;
struct FDreamSkillEffect;

/** Linear gains for one viewer's performance. Duck is the fraction of music left during SFX. */
struct DREAMSKILLPRESENTATION_API FDreamSkillMix
{
	float Sound = 1.f;
	float Music = 1.f;
	float Duck = .5f;
	bool bMuted = false;
};

/** Game-thread owner of a single viewer's 2D voices in the controller's world. */
class DREAMSKILLPRESENTATION_API FDreamSkillAudioFX
{
public:
	FDreamSkillAudioFX() = default;
	FDreamSkillAudioFX(const FDreamSkillAudioFX&) = delete;
	FDreamSkillAudioFX& operator=(const FDreamSkillAudioFX&) = delete;
	~FDreamSkillAudioFX();

	/** Supply all currently visible audio clips. Stop between action generations. */
	void Apply(APlayerController* Viewer, const TArray<FDreamSkillEffect>& Effects, int32 TimeMs,
		const TMap<FName, TObjectPtr<UObject>>& Assets, const FDreamSkillMix& Mix);
	/** Preview voices belong to this player, independent of any world or editor selection. */
	void Preview(const TArray<FDreamSkillEffect>& Effects, int32 TimeMs,
		const TMap<FName, TObjectPtr<UObject>>& Assets, const FDreamSkillMix& Mix);
	void Stop();
	int32 Num() const;

private:
	struct FVoice
	{
		TWeakObjectPtr<UAudioComponent> Audio;
		TStrongObjectPtr<UObject> PreviewOwner;
		int32 StartMs = 0;
		bool bKeep = false;

		void Release();
	};

	void Sample(APlayerController* Viewer, double Clock, const TArray<FDreamSkillEffect>& Effects,
		int32 TimeMs, const TMap<FName, TObjectPtr<UObject>>& Assets, const FDreamSkillMix& Mix);

	TMap<FName, FVoice> Voices;
	double OriginSeconds = 0.;
	int32 LastMs = INDEX_NONE;
};
