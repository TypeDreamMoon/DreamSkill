// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillExecution.h"

class AActor;

enum class EDreamSkillCue : uint8 { SpawnFX, Sound, Shake, HitStop, StopFX, StopSound };

/** One confirmed call. Point snapshots world space at dispatch. Actor is empty for Hit.Point. */
struct DREAMSKILLPRESENTATION_API FDreamSkillFeedback
{
	EDreamSkillCue Kind = EDreamSkillCue::SpawnFX;
	FName Asset;
	FDreamSkillActionHandle Handle;
	FGuid EventId;
	FVector Point = FVector::ZeroVector;
	TWeakObjectPtr<AActor> Actor;
	FName Socket;
	float Amount = 1.f;
	int32 DurationMs = 0;
};

struct DREAMSKILLPRESENTATION_API FDreamSkillFeedbackSink
{
	/** Use an empty HitPoint for grants. The caller owns generation checks and per-call deduplication. */
	static bool Parse(const FString& Call, const FDreamSkillActionHandle& Handle, FGuid EventId,
		const TOptional<FVector>& HitPoint, const TMap<FName, AActor*>& Roles, FDreamSkillFeedback& Out);

	/** Optional local one-shots only. Bind a self-terminating Niagara system, sound or shake class.
	 * HitStop requests and persistent effects belong to the host. No asset resolution or clock writes. */
	static bool Play(AActor* Owner, const FDreamSkillFeedback& Cue, UObject* Asset);
};
