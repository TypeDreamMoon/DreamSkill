// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillResources.h"
#include "DreamSkillProfiler.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"

DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Live preload leases"), STAT_DreamSkillLiveLeases, STATGROUP_DreamSkill);
DECLARE_MEMORY_STAT(TEXT("Idle preloads (estimate)"), STAT_DreamSkillIdleMemory, STATGROUP_DreamSkill);

namespace UE::DreamSkill::Resources
{
	static constexpr int32 MaxEntries = 4096;
	static constexpr int32 MaxLeases = 65536;
	static constexpr int64 MaxCharge = MAX_int64 / (MaxEntries + 1);

	static TAsyncLoadPriority Priority(EDreamSkillLoadTier Tier)
	{
		switch (Tier)
		{
		case EDreamSkillLoadTier::Urgent: return FStreamableManager::AsyncLoadHighPriority;
		case EDreamSkillLoadTier::Background: return -10;
		default: return FStreamableManager::DefaultAsyncLoadPriority;
		}
	}
}

FGuid UDreamSkillResources::Acquire(const FSoftObjectPath& Path, EDreamSkillLoadTier Tier, int64 EstimateBytes)
{
	DSK_PROFILE_SCOPE(Resources);
	using namespace UE::DreamSkill::Resources;
	if (!IsInGameThread() || bClosed || !GetWorld() || GetWorld()->bIsTearingDown || !UAssetManager::IsInitialized()
		|| !Path.IsAsset() || Path.GetLongPackageName().StartsWith(TEXT("/Script/")) ||
		!FPackageName::IsValidObjectPath(Path.ToString()) || Tier > EDreamSkillLoadTier::Urgent ||
		EstimateBytes < 0 || EstimateBytes > MaxCharge || Leases.Num() >= MaxLeases) { return {}; }

	FEntry* Row = Entries.Find(Path);
	if (Row && Row->State == EDreamSkillLoadState::Ready && !Row->Asset.IsValid())
	{
		// Asset reimport or force deletion can invalidate an otherwise pinned object.
		if (Row->Users > 0) { return {}; }
		DEC_MEMORY_STAT_BY(STAT_DreamSkillIdleMemory, Row->Bytes);
		Retained -= Row->Bytes;
		auto Old = MoveTemp(Row->Stream);
		Entries.Remove(Path);
		++Evicted;
		if (Old && Old->IsActive()) { Old->ReleaseHandle(); }
		Row = nullptr;
	}
	if (!Row)
	{
		if (Entries.Num() >= MaxEntries) { Evict(0); }
		if (Entries.Num() >= MaxEntries) { return {}; }
		Row = &Entries.Add(Path);
		Row->Generation = FGuid::NewGuid();
		Row->Tier = Tier;
		Row->Order = ++Order;
		Pending.Add(Path);
	}
	else
	{
		if (Row->State == EDreamSkillLoadState::Ready)
		{
			if (Row->Users == 0)
			{
				DEC_MEMORY_STAT_BY(STAT_DreamSkillIdleMemory, Row->Bytes);
				Retained -= Row->Bytes;
			}
			++Hits;
		}
		else if (Row->State == EDreamSkillLoadState::Failed) { return {}; }
		else
		{
			++Merged;
			if (Tier > Row->Tier)
			{
				Row->Tier = Tier;
				if (Row->Stream) { Row->Stream->SetPriority(Priority(Tier)); }
			}
		}
	}
	Row->Bytes = FMath::Max(Row->Bytes, EstimateBytes);
	++Row->Users;
	const auto Lease = FGuid::NewGuid();
	Leases.Add(Lease, Path);
	INC_DWORD_STAT(STAT_DreamSkillLiveLeases);
	if (Row->State == EDreamSkillLoadState::Queued) { Pump(); }
	return bClosed ? FGuid{} : Lease;
}

void UDreamSkillResources::Pump()
{
	using namespace UE::DreamSkill::Resources;
	if (bClosed || bPumping || !GetWorld() || GetWorld()->bIsTearingDown) { return; }
	TGuardValue<bool> Guard(bPumping, true);
	while (!bClosed && Loading < MaxLoading && !Pending.IsEmpty())
	{
		FEntry* Candidate = nullptr;
		FSoftObjectPath Path;
		// Avoid walking the entire resident cache for each new request.
		for (const auto& QueuedPath : Pending)
		{
			auto& Row = Entries.FindChecked(QueuedPath);
			if (!Candidate || Row.Tier > Candidate->Tier || (Row.Tier == Candidate->Tier && Row.Order < Candidate->Order))
			{
				Candidate = &Row;
				Path = QueuedPath;
			}
		}
		Pending.Remove(Path);

		const FGuid Generation = Candidate->Generation;
		Candidate->State = EDreamSkillLoadState::Loading;
		++Loading;
		++Started;
		FStreamableAsyncLoadParams Params;
		Params.TargetsToStream.Add(Path);
		Params.Priority = Priority(Candidate->Tier);
		Params.OnComplete = FStreamableDelegateWithHandle::CreateUObject(this, &UDreamSkillResources::Resolve, Path, Generation);
		Params.OnCancel = Params.OnComplete;
		// Retain the unmanaged handle until the last user releases and the cache evicts.
		auto Stream = UAssetManager::GetStreamableManager().RequestAsyncLoad(MoveTemp(Params), TEXT("DreamSkill.Preload"));
		auto* Dispatched = Entries.Find(Path);
		if (!Dispatched || Dispatched->Generation != Generation)
		{
			if (Stream && Stream->IsActive()) { Stream->CancelHandle(); }
			continue;
		}
		Dispatched->Stream = Stream;
		if (!Stream || Stream->WasCanceled()) { Resolve(Stream, Path, Generation); }
	}
}

void UDreamSkillResources::Resolve(TSharedPtr<FStreamableHandle> Stream, FSoftObjectPath Path, FGuid Generation)
{
	auto* Row = Entries.Find(Path);
	if (bClosed || !Row || Row->Generation != Generation || Row->State != EDreamSkillLoadState::Loading) { return; }
	--Loading;
	UObject* Asset = Stream && Stream->IsActive() && Stream->HasLoadCompleted() ? Stream->GetLoadedAsset() : nullptr;
	if (IsValid(Asset))
	{
		Row->State = EDreamSkillLoadState::Ready;
		Row->Asset = Asset;
		const SIZE_T Size = Asset->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal);
		Row->Bytes = FMath::Max<int64>(Row->Bytes, FMath::Clamp<int64>(int64(Size), 1024, UE::DreamSkill::Resources::MaxCharge));
	}
	else { Row->State = EDreamSkillLoadState::Failed; }
	Pump();
}

EDreamSkillLoadState UDreamSkillResources::State(FGuid Lease) const
{
	const auto* Path = Leases.Find(Lease);
	const auto* Entry = Path ? Entries.Find(*Path) : nullptr;
	if (!Entry) { return EDreamSkillLoadState::Invalid; }
	return Entry->State == EDreamSkillLoadState::Ready && !Entry->Asset.IsValid() ? EDreamSkillLoadState::Failed : Entry->State;
}

UObject* UDreamSkillResources::Find(FGuid Lease) const
{
	const auto* Path = Leases.Find(Lease);
	const auto* Row = Path ? Entries.Find(*Path) : nullptr;
	if (!Row || Row->State != EDreamSkillLoadState::Ready || !Row->Stream || !Row->Stream->IsActive()) { return nullptr; }
	return Row->Asset.Get();
}

bool UDreamSkillResources::Release(FGuid Lease)
{
	DSK_PROFILE_SCOPE(Resources);
	FSoftObjectPath Path;
	if (!IsInGameThread() || !Leases.RemoveAndCopyValue(Lease, Path)) { return false; }
	DEC_DWORD_STAT(STAT_DreamSkillLiveLeases);
	auto& Row = Entries.FindChecked(Path);
	if (--Row.Users > 0) { return true; }
	if (Row.State == EDreamSkillLoadState::Ready && Row.Asset.IsValid())
	{
		Row.Order = ++Order;
		Retained += Row.Bytes;
		INC_MEMORY_STAT_BY(STAT_DreamSkillIdleMemory, Row.Bytes);
		Evict(Budget);
		return true;
	}
	const bool bLoading = Row.State == EDreamSkillLoadState::Loading;
	if (bLoading) { --Loading; }
	if (bLoading || Row.State == EDreamSkillLoadState::Queued) { ++Canceled; }
	if (Row.State == EDreamSkillLoadState::Queued) { Pending.Remove(Path); }
	auto Stream = MoveTemp(Row.Stream);
	Entries.Remove(Path); // Cancel may synchronously run the delegate.
	if (Stream && Stream->IsActive()) { Stream->CancelHandle(); }
	if (bLoading) { Pump(); }
	return true;
}

void UDreamSkillResources::SetConcurrency(int32 Loads)
{
	MaxLoading = FMath::Clamp(Loads, 1, 128);
	Pump();
}

void UDreamSkillResources::SetBudget(int64 Bytes)
{
	Budget = FMath::Max<int64>(0, Bytes);
	Evict(Budget);
}

void UDreamSkillResources::Trim()
{
	DSK_PROFILE_SCOPE(Resources);
	Evict(0);
}

void UDreamSkillResources::Evict(int64 Limit)
{
	if (Retained > 0 && Limit == 0)
	{
		// World transitions and explicit flushes should be linear in cached paths.
		TArray<TSharedPtr<FStreamableHandle>> Retire;
		for (auto It = Entries.CreateIterator(); It; ++It)
		{
			if (It.Value().Users || It.Value().State != EDreamSkillLoadState::Ready) { continue; }
			Retire.Add(MoveTemp(It.Value().Stream));
			DEC_MEMORY_STAT_BY(STAT_DreamSkillIdleMemory, It.Value().Bytes);
			Retained -= It.Value().Bytes;
			It.RemoveCurrent();
			++Evicted;
		}
		for (auto& Item : Retire) { if (Item && Item->IsActive()) { Item->ReleaseHandle(); } }
		return;
	}
	while (Retained > Limit)
	{
		uint64 Oldest = MAX_uint64;
		FSoftObjectPath Path;
		for (const auto& Pair : Entries)
		{
			if (!Pair.Value.Users && Pair.Value.State == EDreamSkillLoadState::Ready && Pair.Value.Order < Oldest)
			{
				Oldest = Pair.Value.Order;
				Path = Pair.Key;
			}
		}
		if (Path.IsNull()) { break; }
		FEntry Old;
		Entries.RemoveAndCopyValue(Path, Old);
		DEC_MEMORY_STAT_BY(STAT_DreamSkillIdleMemory, Old.Bytes);
		Retained -= Old.Bytes;
		++Evicted;
		if (Old.Stream && Old.Stream->IsActive()) { Old.Stream->ReleaseHandle(); }
	}
}

FDreamSkillResourceStats UDreamSkillResources::Stats() const
{
	FDreamSkillResourceStats Result;
	Result.Entries = Entries.Num();
	Result.Leases = Leases.Num();
	Result.Loading = Loading;
	Result.RetainedBytes = Retained;
	Result.BudgetBytes = Budget;
	Result.Started = Started;
	Result.Merged = Merged;
	Result.Hits = Hits;
	Result.Canceled = Canceled;
	Result.Evicted = Evicted;
	for (const auto& Pair : Entries)
	{
		const auto& Row = Pair.Value;
		Result.Queued += Row.State == EDreamSkillLoadState::Queued;
		const bool bExpired = Row.State == EDreamSkillLoadState::Ready && !Row.Asset.IsValid();
		Result.Ready += Row.State == EDreamSkillLoadState::Ready && !bExpired;
		Result.Failed += Row.State == EDreamSkillLoadState::Failed || bExpired;
		if (Row.Users) { Result.PinnedBytes += Row.Bytes; }
	}
	return Result;
}

void UDreamSkillResources::Deinitialize()
{
	bClosed = true;
	DEC_DWORD_STAT_BY(STAT_DreamSkillLiveLeases, Leases.Num());
	DEC_MEMORY_STAT_BY(STAT_DreamSkillIdleMemory, Retained);
	Leases.Reset();
	Pending.Reset();
	auto Previous = MoveTemp(Entries);
	Retained = 0;
	Loading = 0;
	for (auto& Pair : Previous)
	{
		auto& Stream = Pair.Value.Stream;
		if (!Stream || !Stream->IsActive()) { continue; }
		if (Stream->HasLoadCompleted()) { Stream->ReleaseHandle(); }
		else { Stream->CancelHandle(); }
	}
	Super::Deinitialize();
}
