// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillExecution.h"
#include "UObject/ObjectKey.h"

/** Each channel names one exclusive writer, e.g. Motion.X, Animation.Body or Camera.Main.
 * Role is diagnostic. Two roles resolving to the same object share the same channel. */
struct DREAMSKILLCORE_API FDreamSkillLeaseRequest
{
	UObject* Target = nullptr;
	FName Channel;
	FName Role;
	/** Invoked once for a still-live target on release, loss of a participant or shutdown.
	 * Capture other participants weakly. The requesting owner might already be gone. */
	TFunction<void(UObject&)> Restore;
};

/** Id distinguishes two acquisitions even within the same action generation. */
struct DREAMSKILLCORE_API FDreamSkillLeaseHandle
{
	FGuid Id;
	FDreamSkillActionHandle Action;

	bool operator==(const FDreamSkillLeaseHandle&) const = default;
};

struct DREAMSKILLCORE_API FDreamSkillLeaseInfo
{
	FDreamSkillLeaseHandle Handle;
	TWeakObjectPtr<UObject> Owner, Target;
	FName Channel, Role;
};

/** Game thread only. Share one table among the hosts competing in a scene.
 * Every member of a batch is required. Prune during host updates to unwind lost batches,
 * and Reset before tearing down any services referenced by restoration callbacks.
 * Restoration runs in reverse acquisition order and cannot mutate this table recursively. */
class DREAMSKILLCORE_API FDreamSkillLeaseTable
{
public:
	FDreamSkillLeaseTable() = default;
	~FDreamSkillLeaseTable();
	FDreamSkillLeaseTable(const FDreamSkillLeaseTable&) = delete;
	FDreamSkillLeaseTable& operator=(const FDreamSkillLeaseTable&) = delete;

	/** All or none. Duplicate keys in a batch are rejected. Out changes only on success.
	 * A contention failure fills Conflict with the existing writer. Acquire also prunes stale leases. */
	bool Acquire(UObject* Owner, const FDreamSkillActionHandle& Action, TConstArrayView<FDreamSkillLeaseRequest> Requests,
		FDreamSkillLeaseHandle& Out, FString& Error, FDreamSkillLeaseInfo* Conflict = nullptr);
	/** Keep the exact same batch and restoration callbacks across an internal action transition. */
	bool Handoff(const FDreamSkillLeaseHandle& Current, const FDreamSkillActionHandle& Next, FDreamSkillLeaseHandle& Out);
	bool Release(const FDreamSkillLeaseHandle& Handle);
	bool Find(UObject* Target, FName Channel, FDreamSkillLeaseInfo& Out) const;
	bool IsCurrent(const FDreamSkillLeaseHandle& Handle) const;
	/** Count live object/channel pairs. */
	int32 Num() const;
	/** Return the number of expired batches released. */
	int32 Prune();
	void Reset();

private:
	struct FKey
	{
		FObjectKey Target;
		FName Channel;
		bool operator==(const FKey&) const = default;
		friend uint32 GetTypeHash(const FKey& Key)
		{
			return HashCombineFast(GetTypeHash(Key.Target), GetTypeHash(Key.Channel));
		}
	};
	struct FEntry
	{
		FKey Key;
		FName Role;
		TFunction<void(UObject&)> Restore;
	};
	struct FBatch
	{
		FDreamSkillLeaseHandle Handle;
		TWeakObjectPtr<UObject> Owner;
		TArray<FEntry> Entries;
		bool Live() const;
	};

	void Unwind(int32 Index);
	int32 PruneExpired();
	TArray<FBatch> Batches;
	TMap<FKey, FDreamSkillLeaseInfo> Writers;
	bool bMutating = false;
};
