// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillFeedback.h"
#include "DreamSkillPresentationDriver.h"
#include "DreamSkillStagePlayer.h"
#include "DreamSkillPresentationComponent.generated.h"

class UDreamSkillComponent;
class USceneComponent;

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
	bool IsPlaying() const { return Player.IsPlaying(); }
	bool IsRestoring() const { return Player.IsRestoring(); }
	UActorComponent* Director() const { return Player.Director(); }
	int32 MissingAssets() const { return Missing; }
	const FString& LastError() const { return Failure; }
	/** Use false in externally clocked previews and call AdvanceTail explicitly. */
	bool bAutoTail = true;
	void AdvanceTail(float Seconds);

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
