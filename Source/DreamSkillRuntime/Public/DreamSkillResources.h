// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "UObject/SoftObjectPath.h"
#include "DreamSkillResources.generated.h"

struct FStreamableHandle;

UENUM(BlueprintType)
enum class EDreamSkillLoadTier : uint8 { Background, Normal, Urgent };
enum class EDreamSkillLoadState : uint8 { Invalid, Queued, Loading, Ready, Failed };

struct DREAMSKILLRUNTIME_API FDreamSkillResourceStats
{
	int32 Entries = 0, Leases = 0, Loading = 0, Queued = 0, Ready = 0, Failed = 0;
	/** Byte estimates for retained idle assets versus assets reserved by active callers. */
	int64 RetainedBytes = 0, PinnedBytes = 0, BudgetBytes = 0;
	uint64 Started = 0, Merged = 0, Hits = 0, Canceled = 0, Evicted = 0;
};

/**
 * World-local, game-thread-only asset preloader. One stream per soft path; each caller
 * owns a separate lease. Loading is opt-in. Gameplay must not wait on cosmetic assets.
 * Call Release on every lease, including failed loads. Find returns a borrowed pointer.
 */
UCLASS()
class DREAMSKILLRUNTIME_API UDreamSkillResources final : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	FGuid Acquire(const FSoftObjectPath& Path, EDreamSkillLoadTier Tier = EDreamSkillLoadTier::Normal, int64 EstimateBytes = 0);
	EDreamSkillLoadState State(FGuid Lease) const;
	UObject* Find(FGuid Lease) const;
	bool Release(FGuid Lease);
	/** Budget applies to idle memory only. Active leases cannot be forcibly reclaimed. */
	void SetBudget(int64 Bytes);
	/** Applies to future dispatches. Existing requests are never preempted. */
	void SetConcurrency(int32 Loads);
	/** Evict every idle asset without changing the configured budget. */
	void Trim();
	FDreamSkillResourceStats Stats() const;
	virtual void Deinitialize() override;

private:
	struct FEntry
	{
		FGuid Generation;
		TSharedPtr<FStreamableHandle> Stream;
		TWeakObjectPtr<UObject> Asset;
		EDreamSkillLoadTier Tier = EDreamSkillLoadTier::Normal;
		EDreamSkillLoadState State = EDreamSkillLoadState::Queued;
		int32 Users = 0;
		int64 Bytes = 0;
		uint64 Order = 0;
	};

	TMap<FSoftObjectPath, FEntry> Entries;
	TMap<FGuid, FSoftObjectPath> Leases;
	TSet<FSoftObjectPath> Pending;
	int64 Budget = 64ll * 1024 * 1024;
	int64 Retained = 0;
	int32 MaxLoading = 8;
	int32 Loading = 0;
	uint64 Order = 0;
	uint64 Started = 0, Merged = 0, Hits = 0, Canceled = 0, Evicted = 0;
	bool bPumping = false, bClosed = false;

	void Pump();
	void Resolve(TSharedPtr<FStreamableHandle> Completed, FSoftObjectPath Path, FGuid Generation);
	void Evict(int64 Limit);
};
