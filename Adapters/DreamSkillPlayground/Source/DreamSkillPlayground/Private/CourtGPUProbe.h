// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING
#include "DreamSkillSpacePlayer.h"
#include "GPUProfiler.h"

class ADreamCourtMode;

/** One optional report per unattended game process. Sampling never flushes the renderer. */
class FCourtGPUProbe final
{
public:
	static bool FieldReady(ADreamCourtMode& Court);
	static bool Tick(ADreamCourtMode& Court, const FDreamSkillSpaceStatus& Space);
	static bool Finish(ADreamCourtMode& Court, const TCHAR* Failure = nullptr);
	bool ExpectedFallback(const FDreamSkillSpaceStatus& Space) const;
	bool VerifyReturn(bool bLance, const FDreamSkillSpaceStatus& Space);

private:
	struct FSample
	{
		uint64 GameFrame = 0;
		int32 Frame = 0, Beat = 0, ActionMs = 0;
		FName Move;
		bool bLance = false, bShown = false, bDisjoint = false, bWithin = false;
		double WallMs = 0, GameMs = 0, RenderMs = 0, RHIMs = 0;
		int64 Output = 0, Reserved = 0;
		uint64 UsedLocal = 0, BudgetLocal = 0;
		TArray<double, TInlineAllocator<2>> GPU;
	};

	void Observe(const ADreamCourtMode& Court, const FDreamSkillSpaceStatus& Space);
	bool Write(const ADreamCourtMode& Court, const TCHAR* Failure) const;
	FString Path, Tier, SnapshotPath;
	FIntPoint ViewportSize = FIntPoint::ZeroValue;
	FRHIGPUFrameTimeHistory::FState History;
	TArray<FSample> Samples;
	TOptional<FDreamSkillSpaceStatus> Returns[2];
	double Previous = 0;
	double FieldStart = 0., FieldWallMs = 0.;
	uint32 PeakOutstanding = 0;
	int32 FieldFrames = 0, ReadyFrames = 0;
	bool bTruncated = false;
};
#endif
