// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "DreamSkillLocalView.generated.h"

class AActor;
class APlayerController;
class ACameraActor;
struct FDreamSkillActionHandle;
struct FDreamSkillLocalViewState;
struct FDreamSkillViewSpec;
struct FMinimalViewInfo;

/** One independently owned local camera. All operations run on the game thread. */
class DREAMSKILLPRESENTATION_API FDreamSkillLocalView
{
public:
	FDreamSkillLocalView() = default;
	FDreamSkillLocalView(const FDreamSkillLocalView&) = delete;
	FDreamSkillLocalView& operator=(const FDreamSkillLocalView&) = delete;
	~FDreamSkillLocalView();

	bool Begin(APlayerController* Viewer, const FDreamSkillActionHandle& Handle, const FDreamSkillViewSpec& Spec, FString& Error,
		TFunction<ACameraActor*()> StartDirector = {}, TFunction<void()> StopDirector = {});
	/** Samples are absolute. A sample reaching RecoverMs succeeds and releases the view. */
	bool Sample(const FDreamSkillActionHandle& Expected, int32 LocalMs, const FMinimalViewInfo& Camera);
	void ClearExposure(const FDreamSkillActionHandle& Expected);
	void End(const FDreamSkillActionHandle& Expected);
	bool IsActive() const;
	AActor* CameraActor() const;
	AActor* OriginalTarget() const;

private:
	TSharedPtr<FDreamSkillLocalViewState> State;
	bool bStarting = false;
};

/** Weak ownership index for this world only. A controller has at most one skill view. */
UCLASS()
class DREAMSKILLPRESENTATION_API UDreamSkillLocalViewRegistry final : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void OnWorldEndPlay(UWorld& InWorld) override;

private:
	friend class FDreamSkillLocalView;
	friend struct FDreamSkillLocalViewState;
	TMap<TWeakObjectPtr<APlayerController>, TWeakPtr<FDreamSkillLocalViewState>> Slots;
	FDelegateHandle TargetChanged, ActorDestroyed;
	bool bClosed = false;
	void Shutdown();
	void OnTargetChanged(APlayerController* Viewer, AActor* Previous, AActor* Next);
	void OnDestroyed(AActor* Actor);
};
