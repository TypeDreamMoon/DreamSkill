// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillExecution.h"

enum class EDreamSkillInputPhase : uint8
{
	Pressed, Released, Signal
};

/** One edge of a physical input or a host signal. Times are absolute simulation milliseconds. */
struct DREAMSKILLRUNTIME_API FDreamSkillCommand
{
	uint64 Id = 0;
	FName Trigger;
	int64 At = 0;
	FDreamSkillActionHandle Source;
	bool bTried = false;
	EDreamSkillInputPhase Phase = EDreamSkillInputPhase::Signal;
	/** A release names the original press, even when a new action owns the release. */
	uint64 PressId = 0;
	/** One dispatch only, when a press starts a new action before its release can run. */
	bool bOnEntry = false;
	/** Optional server-reconstructed action time. Never read from an input packet. */
	int32 AuthoredLocalMs = INDEX_NONE;
};

/** Per host. Push before arbitration, consume only after a committed transition, then end the round. */
struct DREAMSKILLRUNTIME_API FDreamSkillInput
{
	void Reset(int32 BufferMs);
	/** Returns a monotonic command ID. Zero means invalid input or an unmatched release. */
	uint64 Push(FName Trigger, int64 At, const FDreamSkillActionHandle& Source);
	const TArray<FDreamSkillCommand>& Commands() const { return Queue; }
	/** Record only a just-pushed physical command. Never backdate the router or the command clock. */
	void SetAuthoritySample(uint64 Id, int32 LocalMs)
	{
		if (Id && Queue.Num() && Queue.Last().Id == Id && Queue.Last().Phase != EDreamSkillInputPhase::Signal)
		{
			Queue.Last().AuthoredLocalMs = LocalMs;
		}
	}

	/** Intersect [Previous, Now], [Open, Close) and command lifetime. Retry only at Now.
	 * Signals and zero-buffer inputs are point events available in their first round only.
	 * The caller selects by trigger and source. Use [0, MAX_int64) for an unwindowed route. */
	bool Matches(const FDreamSkillCommand& Command, int64 Previous, int64 Now, int64 Open, int64 Close) const;
	/** Forget blocked presses and their matching releases without consuming a gameplay command. */
	void DiscardBlocked(TFunctionRef<bool(const FDreamSkillCommand&)> IsBlocked);
	void Tried(uint64 Id);
	bool Consume(uint64 Id);
	/** Consume the accepted press and deliver its same-round paired release once to the action it started. */
	bool ConsumeStarted(uint64 Id, const FDreamSkillActionHandle& Current, int64 Now);
	/** Reserved protects a pending command from expiry and replacement until its decision.
	 * Pass zero to release it. Changing source invalidates previous commands except a paired release transferred by ConsumeStarted. */
	void EndRound(int64 Now, const FDreamSkillActionHandle& Current, uint64 Reserved = 0);
	/** Forget commands and physical holds on death or recovery. Never reuse old IDs. */
	void Clear();

private:
	struct FHold
	{
		uint64 Id;
		int64 At;
	};

	TArray<FDreamSkillCommand> Queue;
	TMap<FName, FHold> Held;
	int32 LifetimeMs = 0;
	uint64 NextId = 1;
	uint64 ReservedId = 0;
	bool bReservedSuperseded = false;
};
