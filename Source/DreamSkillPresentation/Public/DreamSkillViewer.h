// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillExecution.h"
#include "DreamSkillView.h"
#include "DreamSkillCameraRig.h"

struct FDreamSkillRequest;
struct FDreamSkillStageShot;
class APlayerController;
class UDataAsset;
class FDreamSkillLocalView;
struct FMinimalViewInfo;

/** Per local player. Never sent to the authority as part of a skill request. */
enum class EDreamSkillViewPolicy : uint8 { Authored, World, Override, Short, Off, Full, LowBudget };

struct DREAMSKILLPRESENTATION_API FDreamSkillViewSample
{
	EDreamSkillViewMode Mode = EDreamSkillViewMode::World;
	bool bActive = false;
	bool bHideHUD = false;
	bool bBlockMove = false;
	bool bBlockLook = false;
	float Exposure = 0.f;
};

/** A same-world DreamStage camera track evaluated on the skill clock. One binding per viewer. */
class DREAMSKILLPRESENTATION_API FDreamSkillViewer
{
public:
	static FDreamSkillViewSample Evaluate(const FDreamSkillViewSpec& Spec, EDreamSkillViewPolicy Policy, int32 TimeMs);

	bool Begin(APlayerController* Viewer, EDreamSkillViewPolicy Policy, const FDreamSkillRequest& Request,
		UDataAsset* StageAsset, AActor* Owner, const TMap<FName, AActor*>& Actors, FString& Error, bool bStageDirector = false);
	bool Advance(const FDreamSkillActionHandle& Expected, int32 LocalMs);
	void Stop(const FDreamSkillActionHandle& Expected);
	bool IsPlaying() const;
	bool HasDirector() const;
	bool CurrentPOV(FMinimalViewInfo& Out) const;
	void Fallback(const FDreamSkillActionHandle& Expected, bool bShort);
private:
	TSharedPtr<FDreamSkillLocalView> View;
	TSharedPtr<FDreamSkillStageShot> Director;
	TWeakObjectPtr<UDataAsset> Stage;
	TWeakObjectPtr<AActor> OriginalTarget, Origin;
	TMap<FName, TWeakObjectPtr<AActor>> Roles;
	FDreamSkillActionHandle Handle;
	FDreamSkillViewSpec Settings;
	FDreamSkillCameraRig Rig;
	int32 LastMs = INDEX_NONE;
	int32 EndMs = 0;
	bool bStarting = false;
	bool CameraAt(int32 TimeMs, FMinimalViewInfo& Out) const;
};
