// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Stats/Stats.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

DECLARE_STATS_GROUP(TEXT("DreamSkill"), STATGROUP_DreamSkill, STATCAT_Advanced);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Dispatch"), STAT_DreamSkillDispatch, STATGROUP_DreamSkill, DREAMSKILLRUNTIME_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Execution"), STAT_DreamSkillExecution, STATGROUP_DreamSkill, DREAMSKILLRUNTIME_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Routing"), STAT_DreamSkillRouting, STATGROUP_DreamSkill, DREAMSKILLRUNTIME_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Animation"), STAT_DreamSkillAnimation, STATGROUP_DreamSkill, DREAMSKILLRUNTIME_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Collision"), STAT_DreamSkillCollision, STATGROUP_DreamSkill, DREAMSKILLRUNTIME_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Projectile"), STAT_DreamSkillProjectile, STATGROUP_DreamSkill, DREAMSKILLRUNTIME_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Presentation"), STAT_DreamSkillPresentation, STATGROUP_DreamSkill, DREAMSKILLRUNTIME_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Realm"), STAT_DreamSkillRealm, STATGROUP_DreamSkill, DREAMSKILLRUNTIME_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Resources"), STAT_DreamSkillResources, STATGROUP_DreamSkill, DREAMSKILLRUNTIME_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Network"), STAT_DreamSkillNetwork, STATGROUP_DreamSkill, DREAMSKILLRUNTIME_API);

namespace UE::DreamSkill::Profiling
{
	enum class EPhase : uint8
	{
		Dispatch, Execution, Routing, Animation, Collision, Projectile, Presentation, Realm, Resources, Network, Count
	};
	constexpr int32 PhaseCount = int32(EPhase::Count);

	struct FSample
	{
		uint32 Calls = 0;
		double SelfMs = 0., PeakSelfMs = 0.;
	};

	struct FFrame
	{
		uint64 Number = 0;
		double IntervalMs = 0., TotalSelfMs = 0.;
		FSample Phases[PhaseCount];
	};

	struct FHotspot
	{
		EPhase Phase = EPhase::Execution;
		FName Key;
		int64 Calls = 0;
		double SelfMs = 0., PeakSelfMs = 0.;
		uint64 PeakFrame = 0, BusiestFrame = 0;
		uint32 MaxCallsPerFrame = 0;
	};

	/** Main-thread capture, shared across worlds in this process. Immutable copies only.
	 * The history is bounded. Read the recording ID before stopping a capture owned by a tool. */
	struct DREAMSKILLRUNTIME_API FRecorder
	{
		static constexpr int32 Capacity = 600;
		static constexpr int32 MaxHotspots = 512;

		static FString Name(EPhase Phase);
		static uint64 Begin();
		static bool End(uint64 Id);
		static uint64 Recording();
		static void Read(TArray<FFrame>& Frames, TArray<FHotspot>& Hotspots, uint64& TotalFrames, uint64& Unattributed);
		static bool Export(const FString& NewJsonPath);
	};

	/** Exclusive times for the recorder. UE stats and Insights retain normal hierarchical scopes. */
	class DREAMSKILLRUNTIME_API FScope
	{
	public:
		FScope(EPhase Phase, FName Key);
		~FScope();
		FScope(const FScope&) = delete;
		FScope& operator=(const FScope&) = delete;
	private:
		FScope* Parent = nullptr;
		uint64 Start = 0, Nested = 0, Session = 0;
		EPhase Phase;
		FName Key;
	};
}

#if !UE_BUILD_SHIPPING
#define DSK_PROFILE_NAMED(PhaseName, LabelName) \
	TRACE_CPUPROFILER_EVENT_SCOPE(DreamSkill_##PhaseName); \
	SCOPE_CYCLE_COUNTER(STAT_DreamSkill##PhaseName); \
	UE::DreamSkill::Profiling::FScope UE_JOIN(DskProfileScope_, __LINE__)(UE::DreamSkill::Profiling::EPhase::PhaseName, LabelName)
#else
#define DSK_PROFILE_NAMED(PhaseName, LabelName) ((void)0)
#endif
#define DSK_PROFILE_SCOPE(PhaseName) DSK_PROFILE_NAMED(PhaseName, NAME_None)
