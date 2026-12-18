// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillExecution.h"

class AActor;
class UActorComponent;
class UDataAsset;

/** Game-thread bridge for a single action and its optional independent restore interval. */
struct DREAMSKILLPRESENTATION_API FDreamSkillStagePlayer : FNoncopyable
{
	~FDreamSkillStagePlayer();

	bool Start(AActor* Owner, const FDreamSkillActionHandle& Handle, const UDataAsset* Asset,
		const TMap<FName, AActor*>& Roles, FString& Error);
	/** Strictly increasing absolute action time. The director already played the pose at zero. */
	bool Advance(const FDreamSkillActionHandle& Handle, int32 LocalMs);
	/** Reach the authored end and hand the restore interval to AdvanceTail. */
	bool Finish(const FDreamSkillActionHandle& Handle);
	/** Interrupt this play immediately, including any restore interval. */
	bool Skip(const FDreamSkillActionHandle& Handle);
	void AdvanceTail(float Seconds);
	void Reset();

	bool IsPlaying() const { return Number() != 0; }
	bool IsRestoring() const { return bRestoring && IsPlaying(); }
	UActorComponent* Director() const;
	uint32 Number() const;

private:
	TWeakObjectPtr<UActorComponent> Component;
	FDelegateHandle Ended;
	FDreamSkillActionHandle Action;
	uint32 PlayNumber = 0;
	int32 LastMs = 0;
	float Duration = 0.f;
	double TailSeconds = 0.0;
	bool bRestoring = false;
	bool bStarting = false;
	bool bResetPending = false;
};
