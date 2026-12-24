// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillInput.h"

struct DREAMSKILLRUNTIME_API FDreamSkillChoice
{
	/** Index in the supplied merged routes. INDEX_NONE also signals an ambiguous best match. */
	int32 Index = INDEX_NONE;
	/** Synthesized completion has no input to consume. */
	uint64 CommandId = 0;
	int32 Candidates = 0;
};

/** Immutable observation for one arbitration round. All clock samples are absolute milliseconds.
 * Only the caller can reserve an input, attempt the transition or consume a command. */
struct DREAMSKILLRUNTIME_API FDreamSkillArbitration
{
	FName State;
	FDreamSkillActionHandle Current;
	const FDreamSkillAction* Action = nullptr;
	int64 Started = 0, Previous = 0, Now = 0;
	/** Two consecutive montage-clock samples. Negative means the ordinary millisecond clock. */
	int32 PreviousLocalMs = INDEX_NONE, LocalMs = INDEX_NONE;
	bool bCompleted = false, bPending = false;
	TSet<FName> Grants;
	TFunction<bool(double)> ImmuneToStagger;
	double ActionTime(int64 At) const;
	TFunction<bool(FName)> HasTag;
	TFunction<bool(const FString&)> Evaluate;
#if WITH_EDITOR
	TFunction<void(const FDreamSkillRoute&, const TCHAR*)> DebugFiltered;
#endif

	FDreamSkillChoice Choose(const TArray<FDreamSkillRoute>& Routes, const FDreamSkillInput& Input) const;
};
