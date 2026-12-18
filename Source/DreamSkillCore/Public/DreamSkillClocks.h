// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FDreamSkillActionHandle;

/** Root is the single absolute input. All other domains start at zero. */
enum class EDreamSkillClock : uint8 { Combat, Action, Interaction, Input, Presentation, Replay, Root };
enum class EDreamSkillClockDriver : uint8 { Root, ExternalAction };

struct DREAMSKILLCORE_API FDreamSkillClockSample
{
	int64 TimeUs(EDreamSkillClock Domain) const;
	int64 TimeMs(EDreamSkillClock Domain) const;
	/** Pure forward interval query for cues. Repeating or reversing a sample crosses nothing. */
	bool Crossed(const FDreamSkillClockSample& Previous, EDreamSkillClock Domain, int64 AtUs) const;

private:
	friend class FDreamSkillClocks;
	int64 Values[int32(EDreamSkillClock::Root) + 1] = {};
};

/** Id denotes one logical occurrence within a generation, including any target or repeat index. */
struct DREAMSKILLCORE_API FDreamSkillClockEvent
{
	FName Id;
	int64 AtUs = 0;
	EDreamSkillClock Domain = EDreamSkillClock::Action;
};

/** Owner-thread timeline for one execution. Bind the authoritative event list once per action
 * generation. A sampled value never contains dispatch state. Root times are absolute microseconds. */
class DREAMSKILLCORE_API FDreamSkillClocks
{
public:
	FDreamSkillClocks();
	FDreamSkillClocks(const FDreamSkillClocks&) = delete;
	FDreamSkillClocks& operator=(const FDreamSkillClocks&) = delete;
	FDreamSkillClocks(FDreamSkillClocks&&) = default;
	FDreamSkillClocks& operator=(FDreamSkillClocks&&) = default;

	/** End this execution. Discard its history and event ledger. */
	void Reset();
	/** Change a segment from the current instant without a time jump. 1000 = 1x relative to Source.
	 * Initially Action follows Combat, all other domains follow Root. Pause is local and propagates to followers. */
	bool Map(EDreamSkillClock Domain, EDreamSkillClock Source, int32 RatePermille, FString& Error);
	bool Pause(EDreamSkillClock Domain, bool bPaused);
	EDreamSkillClock Source(EDreamSkillClock Domain) const;
	int32 RatePermille(EDreamSkillClock Domain) const;
	bool IsPaused(EDreamSkillClock Domain) const;
	int64 TimeUs(EDreamSkillClock Domain) const { return Now.TimeUs(Domain); }
	int64 TimeMs(EDreamSkillClock Domain) const { return Now.TimeMs(Domain); }
	FDreamSkillClockSample Snapshot() const { return Now; }

	/** Unbound clocks only. For reverse sampling use SampleAt, which changes no clocks or events. */
	bool AdvanceTo(int64 RootUs, FString& Error);
	bool SampleAt(int64 RootUs, FDreamSkillClockSample& Out, FString& Error) const;

	/** Trusted host only. The same execution may enter strictly newer generations.
	 * Each binding starts with default maps at zero. Advance once at zero to dispatch entry events.
	 * Only Combat, Action, Interaction and Input can schedule authoritative events. */
	bool BeginAuthority(const FDreamSkillActionHandle& Handle, TConstArrayView<FDreamSkillClockEvent> Events, FString& Error,
		EDreamSkillClockDriver Driver = EDreamSkillClockDriver::Root);
	/** Return newly committed events in first-crossing root time order, then lexical ID order.
	 * Output is empty on failure. A duplicate timestamp is a successful no-op after entry. */
	bool AdvanceAuthority(const FDreamSkillActionHandle& Expected, int64 RootUs, TArray<FDreamSkillClockEvent>& Out, FString& Error);
	/** For an existing action clock. Here Root equals its supplied Action time. Action cannot be scaled again. */
	bool AdvanceActionMs(const FDreamSkillActionHandle& Expected, int32 ActionMs, TArray<FDreamSkillClockEvent>& Out, FString& Error);

private:
	static constexpr int32 Count = int32(EDreamSkillClock::Root);
	struct FLink
	{
		EDreamSkillClock Parent = EDreamSkillClock::Root;
		int32 Rate = 1000;
		bool bPaused = false;
	};
	struct FSegment
	{
		FDreamSkillClockSample Base;
		FLink Links[Count];
		int32 Remainder[Count] = {};
	};
	FSegment Current;
	TArray<FSegment> History;
	FDreamSkillClockSample Now;
	TSharedPtr<const FDreamSkillActionHandle> Active;
	EDreamSkillClockDriver Mode = EDreamSkillClockDriver::Root;
	TArray<FDreamSkillClockEvent> Queue[Count];
	int32 Next[Count] = {};

	static bool Evaluate(const FSegment& Segment, int64 RootUs, FDreamSkillClockSample& Result, int32* Remainder = nullptr);
	void Split();
	bool Advance(const FDreamSkillActionHandle& Expected, EDreamSkillClockDriver Driver, int64 RootUs,
		TArray<FDreamSkillClockEvent>& Out, FString& Error);
};
