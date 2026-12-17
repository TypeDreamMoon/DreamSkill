// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FDreamSkillDefinition;
struct FDreamSkillContext;
class UDreamSkillBackend;

/** One instance per owner. NAME_None means eligible. Costs and cooldowns belong to the host. */
struct DREAMSKILLRUNTIME_API FDreamSkillEligibility
{
	/** Side-effect-free Require checks. Never changes the event history. */
	FName Check(const FDreamSkillDefinition& Skill, const FDreamSkillContext& Context, const UDreamSkillBackend& Backend) const;

	/** Filter one passive event. Supply its deterministic sample in [0, 1).
	 * When Dedup=Event.Id, each skill remembers the last 1024 distinct eligible events
	 * in arrival order, including failed rolls. An evicted ID is eligible again. */
	FName Trigger(const FDreamSkillDefinition& Skill, const FDreamSkillContext& Context, const UDreamSkillBackend& Backend, double Roll);

	static constexpr int32 HistoryCapacity = 1024;

private:
	struct FHistory
	{
		TSet<FGuid> Seen;
		TArray<FGuid> Arrival;
		int32 Oldest = 0;

		bool Remember(FGuid Id);
	};

	/** Per skill, shared by duplicate slots and consecutive versions for this owner. */
	TMap<FName, FHistory> SeenEvents;
};
