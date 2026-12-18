// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillComponent.h"
#include "DreamSkillAnimationDriver.h"
#include "DreamSkillPresentationDriver.h"
#include "DreamSkillRouter.h"
#include "DreamSkillTreeBridge.h"
#include "GameFramework/Actor.h"
#include "StateTree.h"

bool UDreamSkillComponent::QueueRevision(const UDreamSkillSet& NewSet, UStateTree* Tree, FString& Error)
{
	Error.Reset();
	auto Fail = [&](const TCHAR* Reason) { Error = Reason; return false; };
	if (!IsInGameThread() || bBusy || !Backend || !GetOwner() || GetOwner()->GetNetMode() != NM_Standalone)
	{
		return Fail(TEXT("Reload requires a standalone equipped host outside a callback. Rebind network sessions explicitly."));
	}
	auto* Router = Cast<UDreamSkillRouter>(ClockOwner.Get());
	if (Router && (Router->Skills != this || Router->bInStep)) { return Fail(TEXT("Cannot reload during route dispatch.")); }
	if (NewSet.SetId != SetId || NewSet.SourceFile != SetSource || NewSet.Skills.Num() != Equipped.Num()
		|| (!NewSet.Backend.IsNone() && NewSet.Backend != Backend->Kind()))
	{
		return Fail(TEXT("Changing the set, source, backend or granted slots requires re-equipping."));
	}
	if (NewSet.Version <= SetVersion || (NextSet && NewSet.Version <= NextSet->Version)
		|| NewSet.Fingerprint.IsEmpty() || NewSet.Fingerprint == EquippedFingerprint)
	{
		return Fail(TEXT("Expected a strictly newer publication with a new fingerprint."));
	}
	if (!NewSet.Validate(Error)) { return false; }
	FDreamSkillControls Ranges;
	if (!Ranges.Bind(NewSet, Error)) { return false; }
	TMap<FName, TSharedPtr<FDreamSkillPublication>> Definitions;
	for (const auto& Pair : Equipped)
	{
		const auto Old = Pair.Value->Acquire();
		const auto* Next = NewSet.FindSkill(Pair.Key);
		if (!Next || Next->SkillId != Old->SkillId || Next->Version != NewSet.Version ||
			Next->Ability != Old->Ability || Next->bPassive != Old->bPassive)
		{
			Error = TEXT("Incompatible ability or version for slot ") + Pair.Key.ToString();
			return false;
		}
		auto Copy = MakeShared<FDreamSkillPublication>();
		if (!Copy->Publish(*Next, Error)) { return false; }
		Definitions.Add(Pair.Key, Copy);
	}
	// Check the companion in a separate context before touching the current owner or its queue.
	UDreamSkillTreeBridge* Ready = nullptr;
	if (Router)
	{
		Ready = NewObject<UDreamSkillTreeBridge>(Router);
		if (!Ready->Start(Tree, GetOwner(), NewSet.Fingerprint, TEXT("Idle"), Error)) { return false; }
	}
	else if (Tree && !UDreamSkillTreeBridge::MatchesFingerprint(Tree, NewSet.Fingerprint))
	{
		return Fail(TEXT("Mismatched routing companion."));
	}

	// The compiler can republish onto the same UObject. Freeze all consumable bindings now.
	auto* Snapshot = DuplicateObject<UDreamSkillSet>(&NewSet, GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), NewSet.GetClass(), TEXT("SkillRevision")));
	if (!Snapshot)
	{
		if (Ready) { Ready->Stop(); }
		return Fail(TEXT("Could not snapshot the new set."));
	}
	Snapshot->ClearFlags(RF_Standalone | RF_Public);
	Snapshot->SetFlags(RF_Transient);
	DropRevision();
	NextSet = Snapshot;
	NextBridge = Ready;
	NextDefinitions = MoveTemp(Definitions);
	NextControls = MoveTemp(Ranges);
	TryInstallRevision();
	return true;
}

void UDreamSkillComponent::DropRevision()
{
	if (NextBridge) { NextBridge->Stop(); }
	NextBridge = nullptr;
	NextSet = nullptr;
	NextDefinitions.Reset();
	NextControls = {};
}

void UDreamSkillComponent::TryInstallRevision()
{
	if (!NextSet || bBusy || bRecovering || Active || HasPending() || bResetRequested) { return; }
	auto* Router = Cast<UDreamSkillRouter>(ClockOwner.Get());
	if (Router && (Router->bInStep || Router->State() != TEXT("Idle") || Router->Waiting || !NextBridge)) { return; }
	TGuardValue<bool> Guard(bBusy, true);
	if (Router)
	{
		Router->Bridge->Stop();
		Router->Bridge = NextBridge;
		NextBridge = nullptr;
		Router->Input.Reset(NextSet->InputBufferMs);
		Router->InputMap = NextSet->Inputs;
		Router->Routes = NextSet->Routes;
		Router->Grants.Reset();
	}
	SetRoles = NextSet->RoleDeclarations;
	Equipped = MoveTemp(NextDefinitions);
	EquippedFingerprint = NextSet->Fingerprint;
	EquippedFrameRate = NextSet->FrameRate;
	SetVersion = NextSet->Version;
	Controls = MoveTemp(NextControls);
	// Keep the backend, ability specs, cooldowns and passive deduplication history.
	if (IsValid(AnimationDriver)) { AnimationDriver->OnRevision(*NextSet); }
	if (IsValid(Presentation)) { Presentation->OnRevision(*NextSet); }
	DropRevision();
	if (bResetRequested) { ResetHost(); }
}
