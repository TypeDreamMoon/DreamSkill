// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillFeedback.h"
#include "DreamSkillResources.h"
#include "DreamSkillPresentationDriver.h"
#include "DreamSkillStagePlayer.h"
#include "DreamSkillViewer.h"
#include "DreamSkillSpacePlayer.h"
#include "DreamSkillAudioFX.h"
#include "DreamSkillEffectStatus.h"
#include "DreamSkillPresentationComponent.generated.h"

class UDreamSkillComponent;
class USceneComponent;
class FDreamSkillEffectPlayer;
class FDreamSkillBattlefieldFX;

/** A local cosmetic reference, warmed before a cue is needed. */
USTRUCT(BlueprintType)
struct DREAMSKILLPRESENTATION_API FDreamSkillAssetWarmup
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	TSoftObjectPtr<UObject> Asset;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	EDreamSkillLoadTier Tier = EDreamSkillLoadTier::Normal;

	/** Zero estimates size from the resolved UObject. Supply a floor for expensive external resources. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill", meta = (ClampMin = "0"))
	int32 EstimateKiB = 0;
};

/** Local presentation only. The action clock advances the show, not the other way around. */
UCLASS(ClassGroup=(DreamSkill), meta=(BlueprintSpawnableComponent))
class DREAMSKILLPRESENTATION_API UDreamSkillPresentationComponent : public UDreamSkillPresentationDriver
{
	GENERATED_BODY()
public:
	UDreamSkillPresentationComponent();
	bool Bind(UDreamSkillComponent* Host, const UDreamSkillSet* Set);
	void SetEnabled(bool bInEnabled);
	bool Skip(const FDreamSkillActionHandle& Handle);
	/** Configure independent local players while idle. Explicit viewers take precedence over the owning pawn. */
	bool SetViewer(APlayerController* Viewer, EDreamSkillViewPolicy Policy);
	bool ClearViewers();
	/** Update one local player's gains or mute flag, including during a cast. */
	bool SetMix(APlayerController* Viewer, const FDreamSkillMix& Mix);
	FDreamSkillEffectStatus EffectStatus(APlayerController* Viewer) const;
	/** Opt-in. Bind an approved local scene and prewarm before casting. All gameplay stays on the host. */
	bool BindSpace(APlayerController* Viewer, FName Scene, const FDreamSkillSpaceBinding& Binding);
	bool PrewarmSpace(APlayerController* Viewer, FName Slot, FName Action);
	void CancelPrewarm(APlayerController* Viewer);
	void PumpSpaces();
	FDreamSkillSpaceStatus SpaceStatus(APlayerController* Viewer) const;
	UTextureRenderTarget2D* SpaceOutput(APlayerController* Viewer) const;
	bool SkipViewer(const FDreamSkillActionHandle& Handle, APlayerController* Viewer);
	bool IsViewing(const APlayerController* Viewer) const;
	bool IsPlaying() const;
	bool IsRestoring() const { return Player.IsRestoring(); }
	UActorComponent* Director() const { return Player.Director(); }
	int32 MissingAssets() const { return Missing; }
	/** Live cue and streaming references for diagnostics. Neither call extends a lease. */
	int32 NumHeldCues() const { return Held.Num(); }
	int32 NumPreloads() const { return Preloaded.Num(); }
	const FString& LastError() const { return Failure; }
	/** Use false in externally clocked previews and call AdvanceTail explicitly. */
	bool bAutoTail = true;
	void AdvanceTail(float Seconds);

	/** Key by the same symbols as Assets. Applied on bind and each revision, highest priority first. */
	UPROPERTY(EditAnywhere, Category = "DreamSkill|Streaming")
	TMap<FName, FDreamSkillAssetWarmup> WarmupAssets;

	/** Includes malformed and unavailable requests. Never includes intentional hard overrides. */
	int32 RejectedWarmups() const { return WarmupRejected; }

	/** Request cosmetic assets by the cue symbols in a bound revision, before casting.
	 * Explicit Assets take precedence. Pending loads never delay gameplay or replay a missed cue. */
	bool PreloadAsset(FName Name, const FSoftObjectPath& Path, EDreamSkillLoadTier Tier = EDreamSkillLoadTier::Normal, int64 EstimateBytes = 0);
	EDreamSkillLoadState PreloadState(FName Name) const;
	bool ReleasePreload(FName Name);

	/** Soft-name binding is explicit. No synchronous asset loads in the feedback callback. */
	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UObject>> Assets;
	/** Actor bindings by role name or project symbol. Self and TargetOrSelf have built-in defaults. */
	TMap<FName, TWeakObjectPtr<AActor>> Actors;
	/** Overrides the component used for a Socket(Self, ...) role. */
	TMap<FName, TWeakObjectPtr<USceneComponent>> SocketSources;
	bool bPlayNative = true;

	DECLARE_MULTICAST_DELEGATE_OneParam(FDispatch, const FDreamSkillFeedback&);
	FDispatch OnCue;

	virtual void OnRevision(const UDreamSkillSet& Set) override;
	virtual void BeginAction(const FDreamSkillRequest& Request) override;
	virtual void Sample(const FDreamSkillActionHandle& Handle, int32 LocalMs) override;
	virtual void Notify(const FDreamSkillNotice& Notice) override;
	virtual void NotifyInstant(const FDreamSkillNotice& Notice) override;
	virtual void EndAction(const FDreamSkillActionHandle& Handle, bool bCompleted) override;
	virtual void Interrupt() override;
	virtual void Detach() override;
protected:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	struct FPreload
	{
		FGuid Lease;
		TWeakObjectPtr<UDreamSkillResources> Cache;
		TWeakObjectPtr<UObject> Installed;
	};
	TMap<FName, FPreload> Preloaded;
	UObject* ResolveCueAsset(FName Name) const;
	void InstallPreloads();
	void QueueWarmups();
	int32 WarmupRejected = 0;
	void ClearPreloads();

	struct FTimed
	{
		FDreamSkillFeedback Cue;
		FName Role;
		int32 AtMs = 0;
		bool bPersistent = false;
	};
	struct FResource
	{
		TWeakObjectPtr<UActorComponent> Component;
		EDreamSkillCue Kind;
		FGuid EventId;
		int32 UntilMs;
	};

	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UDataAsset>> Stages;
	TMap<FName, FName> DefaultRoles;
	TWeakObjectPtr<UDreamSkillComponent> Bound;
	FDreamSkillStagePlayer Player;
	TMap<TWeakObjectPtr<APlayerController>, EDreamSkillViewPolicy> ViewPolicies;
	TMap<TWeakObjectPtr<APlayerController>, TMap<FName, FDreamSkillSpaceBinding>> SpaceBindings;
	struct FPrewarm
	{
		FName Slot, Action;
		EDreamSkillViewPolicy Policy = EDreamSkillViewPolicy::Off;
		TSharedPtr<FDreamSkillSpacePlayer> Player;
	};
	TMap<TWeakObjectPtr<APlayerController>, FPrewarm> Prewarms;
	TMap<TWeakObjectPtr<APlayerController>, FDreamSkillSpaceStatus> LastSpaces;
	TMap<FName, TSharedPtr<const FDreamSkillAction>> SpaceActions;
	void ClearPrewarms();
	void StopSpaces();
	void UpdateSpaceTick();
	struct FLocalPlayerView
	{
		TWeakObjectPtr<APlayerController> Controller;
		TSharedPtr<FDreamSkillViewer> Playback;
		TSharedPtr<FDreamSkillSpacePlayer> Space;
		TSharedPtr<FDreamSkillEffectPlayer> Effects;
		bool bLowBudget = false;
	};
	TArray<FLocalPlayerView> LocalViews;
	TSharedPtr<const TArray<FDreamSkillEffect>> Tracks;
	TMap<TWeakObjectPtr<APlayerController>, FDreamSkillMix> Mixes;
	TSharedPtr<FDreamSkillBattlefieldFX> Battlefield;
	int32 EffectTime = INDEX_NONE;
	void SampleEffects(int32 LocalMs);
	void RetireEffects();
	void ClearEffects();
	bool bLocalOnly = false;
	void BeginViews(const FDreamSkillRequest& Request, UDataAsset* Stage);
	FDreamSkillActionHandle Current;
	TMap<FName, TWeakObjectPtr<AActor>> Roles;
	TMap<FName, FName> Sockets;
	TArray<FTimed> Timeline;
	TArray<FResource> Held;
	TSet<FGuid> Delivered;
	FString Failure;
	int32 Cursor = 0;
	int32 Missing = 0;
	bool bEnabled = true;
	bool bSuppressed = true;
	bool bFinishing = false;
	bool bOwnsStage = false;

	TMap<FName, AActor*> LiveRoles() const;
	void ResolveRoles(const FDreamSkillAction& Action);
	bool Locate(FName Role, FDreamSkillFeedback& Cue, USceneComponent*& Anchor) const;
	void Gather(const UDataAsset& Asset);
	void FireThrough(int32 LocalMs);
	void Emit(const FDreamSkillFeedback& Cue, USceneComponent* Anchor = nullptr, bool bPersistent = true, int32 UntilMs = INDEX_NONE);
	void Release(int32 LocalMs, bool bStopFX = false);
};
