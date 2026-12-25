# Streaming cosmetic assets

The presentation component accepts soft references before a cue has to play. In a project that enables DreamSkillPresentation, add a **Warmup Assets** map entry to a DreamSkill Presentation Component. Use the symbol from the skill as its key. Select the project asset and choose Background, Normal or Urgent. Set this up before calling Bind on the equipped component.

For a project that supplies the binding map in C++, the equivalent code takes an existing presentation component and a soft reference that will be available in the cook.

~~~cpp
#include "DreamSkillPresentationComponent.h"

void ConfigureTrail(UDreamSkillPresentationComponent& Show, TSoftObjectPtr<UObject> Trail)
{
    FDreamSkillAssetWarmup& Entry = Show.WarmupAssets.FindOrAdd(TEXT("BladeTrail"));
    Entry.Asset = Trail;
    Entry.Tier = EDreamSkillLoadTier::Urgent;
    Entry.EstimateKiB = 1024;
}
~~~

A successful Bind, a new skill revision or re-enabling the component queues configured assets with urgent entries first. Existing explicit Assets take precedence. Dedicated servers skip presentation requests. To request an extra symbol while idle after Bind, call PreloadAsset with the name, soft path, tier and an optional byte estimate. PreloadState returns Queued, Loading, Ready, Failed or Invalid. An Invalid result can be an intentionally skipped hard reference. RejectedWarmups counts requests rejected during setup. A stream that fails later reports Failed via PreloadState. Release a failed binding before retrying.

Use the loaded type appropriate to the cue. Action-bound material, spatial, sound and other track references are installed at action entry. An individual cue can also use a load that has finished by its dispatch time. A missed cue is never replayed late. Gameplay does not wait for cosmetic delivery. ReleasePreload accepts an individual binding while idle. Disabling, equipping a new revision, detaching and ending play release component-owned leases. A replacement explicit binding is left intact.

## Shared service

All calls run on the game thread. Each world owns a UDreamSkillResources subsystem. Acquire returns a distinct FGuid per request. Hold the lease while using the borrowed Find result, then call Release exactly once, including after failure. Releasing the last waiter retires a queued request or cancels its stream handle. A late completion cannot claim a new generation. Callers in another world have independent leases. Unreal's streaming system may share backing data across worlds.

The default is eight dispatched paths at a time. SetConcurrency accepts 1–128. Increasing priority reorders a queued request. A request already dispatched to UE may have begun I/O. The component's optional EstimateKiB supplies a lower bound converted into bytes. The service charges the greater of that estimate, UObject EstimatedTotal and 1 KiB. SetBudget changes the idle retention budget, initially 64 MiB. Trim drops idle handles immediately. Active leases stay protected. Check Stats().PinnedBytes separately when planning memory. Releasing an idle handle permits garbage collection. Another UE reference or an engine pool may still own the object, so these estimates cannot measure exact GPU usage.

Transient timeline cues use the engine's manual Niagara pool until their range ends or playback is interrupted. Fire-and-forget Niagara cues use automatic release. The world manager, component pooling settings and Niagara asset's MaxPoolSize control reuse. The asset cache budget does not limit the Niagara component pool.

Run the DreamSkill.Resources. automation filter in an isolated rendering editor with the built-in basic shapes and Niagara RadialBurst template installed. WorldShutdown covers cancellation and priority promotion. StreamLifetime covers merged requests, GC, activation, cache hits and eviction. PresentationBindings covers automatic soft references and rebinds. NiagaraReuse checks attachment reset and concurrent effects on a rendering RHI.
