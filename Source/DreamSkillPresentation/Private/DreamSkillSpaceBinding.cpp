// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillPresentationComponent.h"
#include "DreamSkillComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/PlayerController.h"

bool UDreamSkillPresentationComponent::BindSpace(APlayerController* Viewer, FName Scene, const FDreamSkillSpaceBinding& Binding)
{
	if (!Bound.IsValid() || Current.ExecutionId.IsValid() || Scene.IsNone() || !IsValid(Viewer) ||
		Viewer->GetWorld() != GetWorld() || !Viewer->IsLocalController() || !Binding.AcceptFrame ||
		!Binding.Mesh.IsValid() || Binding.Mesh->GetWorld() != GetWorld() || !Binding.SourceToRealm.IsValid()) { return false; }
	CancelPrewarm(Viewer);
	SpaceBindings.FindOrAdd(Viewer).Add(Scene, Binding);
	return true;
}

bool UDreamSkillPresentationComponent::PrewarmSpace(APlayerController* Viewer, FName Slot, FName Action)
{
	if (!Bound.IsValid() || Current.ExecutionId.IsValid() || !IsValid(Viewer) || !bEnabled ||
		Viewer->GetWorld() != GetWorld() || !Viewer->IsLocalController()) { return false; }
	const FName Key(*(Slot.ToString() + TEXT(".") + Action.ToString()));
	const auto Definition = SpaceActions.FindRef(Key);
	if (!Definition) { return false; }
	const auto* Bindings = SpaceBindings.Find(Viewer);
	const auto* Binding = Bindings ? Bindings->Find(Definition->Space.Scene) : nullptr;
	const auto Policy = ViewPolicies.FindRef(Viewer);
	if (!Binding || !FDreamSkillSpacePlayer::Evaluate(Definition->Space, Policy, 0, true, false).bRequested) { return false; }
	const auto Inputs = *Binding;
	CancelPrewarm(Viewer);
	LastSpaces.Remove(Viewer);
	auto Session = MakeShared<FDreamSkillSpacePlayer>();
	Prewarms.Add(Viewer, FPrewarm{Slot, Action, Policy, Session});
	const bool bOK = Session->Prepare(this, Viewer, *Definition, &Inputs, Policy, Stages.FindRef(Key).Get());
	UpdateSpaceTick();
	return bOK;
}

void UDreamSkillPresentationComponent::CancelPrewarm(APlayerController* Viewer)
{
	FPrewarm Old;
	if (Prewarms.RemoveAndCopyValue(Viewer, Old)) { Old.Player->Stop(); }
	UpdateSpaceTick();
}

void UDreamSkillPresentationComponent::ClearPrewarms()
{
	auto Pending = MoveTemp(Prewarms);
	for (const auto& Item : Pending) { Item.Value.Player->Stop(); }
	UpdateSpaceTick();
}

void UDreamSkillPresentationComponent::StopSpaces()
{
	const auto Entries = LocalViews;
	for (const auto& Entry : Entries)
	{
		if (Entry.Space)
		{
			Entry.Space->Stop();
			LastSpaces.Add(Entry.Controller, Entry.Space->Status());
		}
	}
}

void UDreamSkillPresentationComponent::PumpSpaces()
{
	const auto Pending = Prewarms;
	for (const auto& Item : Pending)
	{
		if (Item.Key.IsValid()) { Item.Value.Player->Pump(); }
		else { Item.Value.Player->Stop(); Prewarms.Remove(Item.Key); }
	}
	const auto Views = LocalViews;
	for (const auto& Entry : Views) { if (Entry.Space) { Entry.Space->Pump(); } }
	RetireEffects();
	UpdateSpaceTick();
}

void UDreamSkillPresentationComponent::UpdateSpaceTick()
{
	bool bPump = bAutoTail && bFinishing && Player.IsRestoring();
	for (const auto& Item : Prewarms)
	{
		const auto Info = Item.Value.Player->Status();
		bPump |= !Info.bReleased && !Info.bReady;
	}
	for (const auto& Entry : LocalViews) { bPump |= Entry.Space && !Entry.Space->Status().bReleased; }
	SetComponentTickEnabled(bPump || (Tracks && IsPlaying()));
}

FDreamSkillSpaceStatus UDreamSkillPresentationComponent::SpaceStatus(APlayerController* Viewer) const
{
	for (const auto& Entry : LocalViews)
	{
		if (Entry.Controller.Get() == Viewer && Entry.Space) { return Entry.Space->Status(); }
	}
	if (const auto* Pending = Prewarms.Find(Viewer)) { return Pending->Player->Status(); }
	return LastSpaces.FindRef(Viewer);
}

UTextureRenderTarget2D* UDreamSkillPresentationComponent::SpaceOutput(APlayerController* Viewer) const
{
	for (const auto& Entry : LocalViews)
	{
		if (Entry.Controller.Get() == Viewer && Entry.Space) { return Entry.Space->Output(); }
	}
	if (const auto* Pending = Prewarms.Find(Viewer)) { return Pending->Player->Output(); }
	return nullptr;
}
