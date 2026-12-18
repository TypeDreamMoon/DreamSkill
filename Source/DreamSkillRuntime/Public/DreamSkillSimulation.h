// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillBackend.h"

/** One dispatch round. Queue commands in order at Now. Supply deltas as absolute balances.
 * Context describes this round only. Grants persist until the next action change. */
struct DREAMSKILLRUNTIME_API FDreamSkillSimStep
{
	int64 Now = 0;
	TArray<FName> Commands;
	TMap<FName, float> Resources;
	/** External writes after the first successful cost check, before payment. Never refunded. */
	TMap<FName, float> BeforeCommit;
	FDreamSkillContext Context;
	TSet<FName> Grants;
	/** Optional synchronous backend veto after preflight. */
	FName Reject;
};

/** Post-round route and economy snapshot. Execution is the ordinal of the active cast, zero while idle.
 * Source refers to this round's selected edge. Cooldowns are remaining milliseconds by skill ID. */
struct DREAMSKILLRUNTIME_API FDreamSkillSimFrame
{
	int64 Now = 0, InputAt = -1;
	FName State, Edge, Trigger, Reason, Window;
	int32 LocalMs = 0, Execution = 0, Generation = 0, Commits = 0, Consumed = 0, Candidates = 0;
	uint64 CommandId = 0;
	FString SourceFile;
	int32 SourceLine = 0;
	FGuid RouteId;
	EDreamSkillResult Result = EDreamSkillResult::RejectedStopped;
	bool bConsumed = false, bFallback = false, bOverride = false;
	/** Accepted input IDs include buffered commands even in rounds without a selected edge. */
	TArray<uint64> Submitted;
	TArray<FName> Commands;
	TArray<FName> OpenWindows;
	TMap<FName, float> Resources;
	TMap<FName, int64> Cooldowns;
};

/** Synchronous routing and cost model. No world, StateTree instance, abilities or gameplay effects.
 * Animation, effects, motion and collision are outside the model. Supply deterministic grant/target
 * observations and a pure context evaluator. Unsupported activation paths fail explicitly. */
struct DREAMSKILLRUNTIME_API FDreamSkillSimulation
{
	static constexpr int32 MaxSteps = 65536;
	static bool Replay(const UDreamSkillSet& Set, const TArray<FDreamSkillSimStep>& Steps,
		TArray<FDreamSkillSimFrame>& Out, FString& Error);

	/** Returns INDEX_NONE for equal traces. Reports the first mismatch and previous common sample.
	 * Only rounded remaining cooldowns use a tolerance. All authored timestamps are exact. */
	static int32 FirstDifference(const TArray<FDreamSkillSimFrame>& Expected, const TArray<FDreamSkillSimFrame>& Actual,
		FString& Report, int32 CooldownToleranceMs = 0);
};
