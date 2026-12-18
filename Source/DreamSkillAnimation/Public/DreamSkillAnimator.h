// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillAnimationDriver.h"
#include "DreamSkillMontagePlayer.h"
#include "DreamSkillAnimator.generated.h"

class UDreamSkillComponent;
class USkeletalMeshComponent;

/** Optional game-thread bridge from committed skills to the actor's existing animation graph. */
UCLASS(Transient)
class DREAMSKILLANIMATION_API UDreamSkillAnimator : public UDreamSkillAnimationDriver
{
	GENERATED_BODY()

public:
	/** Attach after Equip, before starting an action. All resources must already be loaded. */
	bool Bind(UDreamSkillComponent* Host, const UDreamSkillSet* Set, USkeletalMeshComponent* Mesh, FString& Error);

	/** Direct animation names and .dam keys point to assets owned by the project. */
	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UAnimationAsset>> Assets;
	/** Optional DreamAnim set for graphs without the active/pending pair. */
	UPROPERTY(Transient)
	TObjectPtr<UObject> ExplicitSet;
	/** Per-channel masks provided by the graph. These describe existing layers, never create bones. */
	TMap<FName, FName> GraphMasks;

	const FString& LastError() const { return Failure; }
	TArray<FDreamSkillLayerSample> Samples() const { return Player.Samples(); }
	/** Snapshot captured at commit. A live animation set change does not retarget this binding. */
	const FDreamSkillPlayback* Playback(const FDreamSkillActionHandle& Handle) const;

	virtual void OnRevision(const UDreamSkillSet& Set) override;
	virtual FName Prepare(const FDreamSkillRequest& Request, TSharedPtr<FDreamSkillPreparedAnimation>& Out) override;
	virtual bool Play(const FDreamSkillRequest& Request, const FDreamSkillPreparedAnimation& Prepared, UDreamSkillBackend& Backend) override;
	virtual bool Sample(const FDreamSkillActionHandle& Handle, int32 FallbackMs, int32& LocalMs) override;
	virtual void Stop(const FDreamSkillActionHandle& Handle) override;

private:
	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillSet> Bindings;
	TWeakObjectPtr<USkeletalMeshComponent> Target;
	TWeakObjectPtr<UAnimInstance> ActiveInstance;
	FDreamSkillMontagePlayer Player;
	FDreamSkillActionHandle Playing;
	FDreamSkillPlayback Live;
	FString Failure;
};
