// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
class FAutomationTestBase;

namespace UE::DreamSkill::Tests::Scale
{
	/** Durations are batch wall time in milliseconds, without the per-unit assertions. */
	struct FRun
	{
		static constexpr int32 WarmupCycles = 3;
		static constexpr int32 TickRate = 64;
		static constexpr int32 FramesPerCycle = 6;

		bool bScheduled = false;
		int32 Units = 0;
		int32 Active = 0;
		int32 Cycles = 0;
		int32 Starts = 0, Entries = 0, Ends = 0, Contacts = 0, Finished = 0;
		int32 Resets = 0, Removed = 0;
		uint64 IdleVisits = 0, Visits = 0, Samples = 0, DriverSamples = 0, Dispatches = 0;
		uint64 ObjectBytes = 0;
		int64 PhysicalChange = 0, VirtualChange = 0;
		double SetupMs = 0., TeardownMs = 0.;
		TArray<double> Idle, Requests, Handoffs, Advancing, ContactsTick, Completion, ActiveFrame;
	};

	/** Every cell uses a fresh game world and a fresh population. Only tests call this. */
	bool Measure(FAutomationTestBase& Test, int32 Units, int32 Active, int32 Cycles, bool bScheduled, FRun& Out);
}
#endif
