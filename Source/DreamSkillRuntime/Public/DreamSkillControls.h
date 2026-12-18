// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UDreamSkillSet;

/** Authority-side control ranges, independent of presentation and indexed by equipped slot and action. */
struct DREAMSKILLRUNTIME_API FDreamSkillControls
{
	/** Bind a validated set by value. Errors leave the previous binding intact. */
	bool Bind(const UDreamSkillSet& Set, FString& Error);

	/** Sample [StartMs, EndMs) for a physical or logical trigger, including its release edge. */
	bool IsBlocked(FName Slot, FName Action, int64 LocalMs, FName Trigger) const;

	/** The most restrictive active movement limit in [0, 1]. Defaults to normal speed. */
	float MoveScale(FName Slot, FName Action, int64 LocalMs) const;

private:
	struct FRange
	{
		int32 StartMs = 0, EndMs = 0;
		TSet<FName> Blocked;
		float Scale = 1.f;

		bool Contains(int64 LocalMs) const { return StartMs <= LocalMs && LocalMs < EndMs; }
	};

	using FKey = TPair<FName, FName>;
	TMap<FKey, TArray<FRange>> Ranges;
};
