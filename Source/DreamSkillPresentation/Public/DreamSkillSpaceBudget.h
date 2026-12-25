// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class ULocalPlayer;

/** Game-thread admission policy for optional rendered worlds. Byte limits refer to
 * BGRA8 outputs, not render graph transients, driver heaps, textures or meshes. */
struct DREAMSKILLPRESENTATION_API FDreamSkillSpaceLimits
{
	int64 TotalBytes = 64ll * 1024 * 1024;
	int64 ViewerBytes = 64ll * 1024 * 1024;
	int32 MaxViews = 4;
	/** Zero keeps only the authored action-clock deadline. */
	double MaxReadyMs = 0.;
	/** Leave headroom above a healthy 60 Hz vsync interval so recovery remains reachable. */
	double OverMs = 22., RecoverMs = 18.;
	int32 SlowFrames = 6, FastFrames = 45;
	/** Consecutive full-quality entry misses demote the next request by the same viewer and scene. */
	int32 MissLimit = 2;
};

struct DREAMSKILLPRESENTATION_API FDreamSkillSpaceBudgetStats
{
	int64 UsedBytes = 0, PeakBytes = 0;
	int32 Active = 0, Reduced = 0, Denied = 0, TimedOut = 0;
};

struct DREAMSKILLPRESENTATION_API FDreamSkillSpaceGrant
{
	uint64 Ticket = 0;
	FIntPoint Size = FIntPoint::ZeroValue;
	int64 Bytes = 0, LimitBytes = 0;
	double FrameMs = 0., MaxReadyMs = 0.;
	FName Reason;
	bool bLow = false, bPressure = false;
};

/** Share one pool across the local viewers of a game instance. Every Prepare reserves
 * before starting async work. In-flight shots never resize in response to feedback. */
class DREAMSKILLPRESENTATION_API FDreamSkillSpaceBudget final
{
public:
	explicit FDreamSkillSpaceBudget(const FDreamSkillSpaceLimits& InLimits = {});
	FDreamSkillSpaceBudget(const FDreamSkillSpaceBudget&) = delete;
	FDreamSkillSpaceBudget& operator=(const FDreamSkillSpaceBudget&) = delete;

	/** Supply measured wall / GPU time once per frame. Zero denotes a missing channel.
	 * A null viewer reports shared device pressure. Local samples affect only that seat. */
	bool Observe(uint64 Frame, double WallMs, double GpuMs = 0., ULocalPlayer* Viewer = nullptr);
	FDreamSkillSpaceGrant Reserve(ULocalPlayer* Viewer, FName Scene, FIntPoint Full, FIntPoint Reduced,
		bool bPreferLow = false, int64 SceneLimitBytes = MAX_int64);
	/** Report either a confirmed frame or a missed first-frame deadline exactly once per ticket. */
	bool RecordReady(uint64 Ticket, bool bMissed);
	bool Release(uint64 Ticket);
	FDreamSkillSpaceBudgetStats Snapshot() const { return Stats; }

private:
	struct FPressure
	{
		uint64 Frame = 0;
		double Ms = 0.;
		int32 Bad = 0, Good = 0;
		bool bLimited = false, bSampled = false;
	};
	struct FSeat
	{
		int64 Bytes = 0;
		FPressure Pressure;
		TMap<FName, int32> Misses;
	};
	struct FLease
	{
		TWeakObjectPtr<ULocalPlayer> Viewer;
		FName Scene;
		int64 Bytes = 0;
		bool bRecorded = false;
	};
	FDreamSkillSpaceLimits Limits;
	FDreamSkillSpaceBudgetStats Stats;
	uint64 LastTicket = 0;
	FPressure Device;
	TMap<TWeakObjectPtr<ULocalPlayer>, FSeat> Seats;
	TMap<uint64, FLease> Leases;
};
