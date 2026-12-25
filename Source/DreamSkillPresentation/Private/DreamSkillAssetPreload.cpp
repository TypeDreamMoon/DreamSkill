// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillPresentationComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

void UDreamSkillPresentationComponent::QueueWarmups()
{
	WarmupRejected = 0;
	if (!bEnabled || WarmupAssets.IsEmpty() || !Bound.IsValid() || !GetOwner() || GetOwner()->GetNetMode() == NM_DedicatedServer) { return; }
	TArray<FName> Names;
	WarmupAssets.GetKeys(Names);
	Names.Sort([this](FName A, FName B)
	{
		const auto Left = WarmupAssets.FindChecked(A).Tier;
		const auto Right = WarmupAssets.FindChecked(B).Tier;
		return Left != Right ? Left > Right : A.LexicalLess(B);
	});
	for (FName Name : Names)
	{
		if (Assets.Contains(Name)) { continue; }
		const auto& Spec = WarmupAssets.FindChecked(Name);
		if (!PreloadAsset(Name, Spec.Asset.ToSoftObjectPath(), Spec.Tier, int64(Spec.EstimateKiB) * 1024)) { ++WarmupRejected; }
	}
}

bool UDreamSkillPresentationComponent::PreloadAsset(FName Name, const FSoftObjectPath& Path,
	EDreamSkillLoadTier Tier, int64 EstimateBytes)
{
	auto* World = GetWorld();
	if (!bEnabled || Name.IsNone() || !Bound.IsValid() || !World || !GetOwner() || GetOwner()->GetNetMode() == NM_DedicatedServer ||
		(Current.ExecutionId.IsValid() && !bFinishing) || Preloaded.Contains(Name) || Assets.Contains(Name)) { return false; }
	auto* Cache = World->GetSubsystem<UDreamSkillResources>();
	if (!Cache) { return false; }
	const auto Lease = Cache->Acquire(Path, Tier, EstimateBytes);
	if (!Lease.IsValid()) { return false; }
	Preloaded.Add(Name, FPreload{Lease, Cache, {}});
	return true;
}

EDreamSkillLoadState UDreamSkillPresentationComponent::PreloadState(FName Name) const
{
	const auto* Entry = Preloaded.Find(Name);
	if (Entry && Entry->Cache.IsValid()) { return Entry->Cache->State(Entry->Lease); }
	return EDreamSkillLoadState::Invalid;
}

UObject* UDreamSkillPresentationComponent::ResolveCueAsset(FName Name) const
{
	if (const auto* Hard = Assets.Find(Name)) { return Hard->Get(); }
	const auto* Entry = Preloaded.Find(Name);
	return Entry && Entry->Cache.IsValid() ? Entry->Cache->Find(Entry->Lease) : nullptr;
}

void UDreamSkillPresentationComponent::InstallPreloads()
{
	// Material, sound and spatial track bindings are snapshots taken at action start.
	// Per-event cues can also resolve a stream that finished later via ResolveCueAsset.
	for (auto& Pair : Preloaded)
	{
		if (Assets.Contains(Pair.Key)) { continue; }
		if (auto* Asset = ResolveCueAsset(Pair.Key))
		{
			Assets.Add(Pair.Key, Asset);
			Pair.Value.Installed = Asset;
		}
	}
}

bool UDreamSkillPresentationComponent::ReleasePreload(FName Name)
{
	if (Current.ExecutionId.IsValid()) { return false; }
	FPreload Previous;
	if (!Preloaded.RemoveAndCopyValue(Name, Previous)) { return false; }
	if (Previous.Installed.IsValid() && Assets.FindRef(Name).Get() == Previous.Installed.Get())
	{
		Assets.Remove(Name);
	}
	if (auto* Cache = Previous.Cache.Get()) { Cache->Release(Previous.Lease); }
	return true;
}

void UDreamSkillPresentationComponent::ClearPreloads()
{
	auto Old = MoveTemp(Preloaded);
	for (auto& Pair : Old)
	{
		const auto& Previous = Pair.Value;
		if (Previous.Installed.IsValid() && Assets.FindRef(Pair.Key).Get() == Previous.Installed.Get())
		{
			Assets.Remove(Pair.Key);
		}
		if (auto* Cache = Previous.Cache.Get()) { Cache->Release(Previous.Lease); }
	}
}
