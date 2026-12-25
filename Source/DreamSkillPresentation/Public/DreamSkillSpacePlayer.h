// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillViewer.h"
#include "DreamSkillSpace.h"
#include "DreamSkillSpaceBudget.h"

class ULocalPlayer;
class USkeletalMeshComponent;
class UStaticMeshComponent;
class UTextureRenderTarget2D;
class UWorld;
struct FDreamSkillSpaceRun;
class FDreamSkillEffectPlayer;

/** Project-approved local scenery. Callbacks run on the game thread and must weakly capture external UObjects. */
struct DREAMSKILLPRESENTATION_API FDreamSkillSpaceBinding
{
	TWeakObjectPtr<USkeletalMeshComponent> Mesh;
	TWeakObjectPtr<UStaticMeshComponent> Weapon;
	FTransform SourceToRealm = FTransform::Identity;
	TSoftObjectPtr<UWorld> Map;
	TFunction<bool(UWorld&, AActor&)> BuildScene;
	/** Required content check after the current capture fence, before the first presentation. */
	TFunction<bool(UTextureRenderTarget2D&, AActor&)> AcceptFrame;
	/** Optional local-bone animation override. Values are copied before returning to the live actor. */
	TFunction<bool(int32, TArray<FTransform>&)> Pose;
	/** Shading and exposure for this viewer's presentation only. Never mutate shared materials or the host. */
	TFunction<void(int32, FMinimalViewInfo&)> Grade;
	/** Sample scenery on the action clock after proxy posing, including the prewarm frame. */
	TFunction<void(AActor&, int32)> UpdateScene;
	/** Interpret single-actor stage shots in the character frame instead of the mesh's imported axes. */
	bool bAnchorToOwner = false;
	/** Optional shared, per-game budget. The scene limit applies to this binding only. */
	TSharedPtr<FDreamSkillSpaceBudget> Budget;
	int64 SceneLimitBytes = MAX_int64;
};

struct DREAMSKILLPRESENTATION_API FDreamSkillSpaceStatus
{
	FDreamSkillActionHandle Handle;
	FName Scene;
	FIntPoint Size = FIntPoint::ZeroValue;
	bool bRequested = false, bReady = false, bShown = false, bFallback = false, bReleased = false;
	bool bTaken = false, bMatched = false, bHostDirector = false, bRealmDirector = false;
	int32 Shows = 0, Hides = 0, Captures = 0, Rejected = 0, Advances = 0;
	int64 Bytes = 0, PeakBytes = 0;
	float ReturnErrorCm = 0, ReturnAngleDeg = 0, ReturnFovError = 0;
	float BoneErrorCm = 0, WeaponErrorCm = 0;
	double ReadyMs = 0, BudgetMs = 0;
	int32 ShowAtMs = INDEX_NONE;
	int64 ReservedBytes = 0, BudgetLimitBytes = 0;
	FName BudgetReason;
	bool bLowBudget = false, bBudgetDenied = false, bTimedOut = false, bUnderPressure = false;
	uint64 Serial = 0;
	FString Reason;
};

struct DREAMSKILLPRESENTATION_API FDreamSkillSpaceSample
{
	bool bRequested = false, bInside = false, bFallback = false, bSkipped = false;
	EDreamSkillViewPolicy LocalPolicy = EDreamSkillViewPolicy::Off;
	FIntPoint Size = FIntPoint::ZeroValue;
};

/** Per-viewer presentation. No combat, input or clock ownership is transferred to a secondary world. */
class DREAMSKILLPRESENTATION_API FDreamSkillSpacePlayer
{
public:
	static FDreamSkillSpaceSample Evaluate(const FDreamSkillSpaceSpec& Spec, EDreamSkillViewPolicy Policy,
		int32 TimeMs, bool bReady, bool bSkipped);
	FDreamSkillSpacePlayer() = default;
	~FDreamSkillSpacePlayer();
	FDreamSkillSpacePlayer(const FDreamSkillSpacePlayer&) = delete;
	FDreamSkillSpacePlayer& operator=(const FDreamSkillSpacePlayer&) = delete;

	bool Prepare(UObject* Owner, APlayerController* PC, const FDreamSkillAction& Action, const FDreamSkillSpaceBinding* Binding,
		EDreamSkillViewPolicy Policy, UDataAsset* Asset);
	bool Attach(const FDreamSkillActionHandle& Handle, const TSharedPtr<FDreamSkillViewer>& Viewer,
		const TSharedPtr<FDreamSkillEffectPlayer>& Effects = {});
	void Pump();
	void Sample(const FDreamSkillActionHandle& Handle, int32 LocalMs);
	void Stop();
	FDreamSkillSpaceStatus Status() const;
	UTextureRenderTarget2D* Output() const;
private:
	TSharedPtr<FDreamSkillSpaceRun> Run;
};
