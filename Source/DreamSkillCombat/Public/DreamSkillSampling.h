// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillDefinition.h"

struct DREAMSKILLCOMBAT_API FDreamSkillHitSample
{
	int32 EventIndex = INDEX_NONE;
	double AtMs = 0.;

	/** Finish the previous sweep up to, but excluding, AtMs. Never query an extra overlap here. */
	bool bClosing = false;
};

/** Own one ledger per execution and action generation. Event indices refer to that immutable action. */
struct DREAMSKILLCOMBAT_API FDreamSkillSampling
{
	/** Publish a complete chronological schedule on success. Repeat policy never changes the query cadence. */
	static bool Build(const FDreamSkillDefinition& Skill, const FDreamSkillAction& Action,
		TArray<FDreamSkillHitSample>& Out, FString& Error);

	/** Check actual contact time. Only confirmed contacts consume a target's eligibility. */
	bool Eligible(int32 EventIndex, uint64 TargetId, double AtMs, int32 RepeatIntervalMs) const;
	void Confirm(int32 EventIndex, uint64 TargetId, double AtMs);

private:
	TMap<TPair<int32, uint64>, double> LastContactMs;
};
