// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Profiling
{
	/** One system seen by a skill during this recording. No GPU sample is distinct from a zero-duration dispatch. */
	struct FEffectSample
	{
		FName System;
		uint64 Observations = 0;
		uint64 Dispatches = 0;
		uint64 TotalUs = 0;
		uint64 PeakUs = 0;
	};

	/** Optional producers bind on the game thread. No Niagara or RHI dependency in the skill runtime. */
	class DREAMSKILLRUNTIME_API FEffectProfile
	{
	public:
		DECLARE_MULTICAST_DELEGATE_OneParam(FChanged, uint64 /* Recording, zero when stopped */);
		static FChanged& OnChanged();
		static bool Observe(uint64 Recording, FName System);
		static void Dispatch(uint64 Recording, FName System, uint64 Microseconds);
		static void Read(TArray<FEffectSample>& Out, uint64& Dropped);
	};
}
