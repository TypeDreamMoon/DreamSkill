// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillExecution.h"

/** Small server-only ring of observed action clocks. No actor transforms or damage history.
 * Sample() interpolates only within a continuous generation; it never extrapolates a future tick. */
struct DREAMSKILLRUNTIME_API FDreamSkillNetHistory
{
	static constexpr int32 MaximumMs = 150;
	void Clear();
	void Record(const FDreamSkillActionHandle& Current, int64 ServerMs, int32 LocalMs);
	int32 Sample(const FDreamSkillActionHandle& Current, int64 ServerMs, int64 RequestMs, int32 BudgetMs) const;

private:
	struct FPoint { int64 Server = 0; int32 Local = 0; };
	FDreamSkillActionHandle Source;
	TArray<FPoint> Points;
	int32 Write = 0;
	static constexpr int32 Capacity = 64;
	const FPoint& Previous(int32 Step) const { return Points[(Write + Capacity - Step - 1) % Capacity]; }
};
