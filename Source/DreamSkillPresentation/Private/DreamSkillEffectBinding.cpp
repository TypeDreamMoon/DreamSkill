// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillPresentationComponent.h"
#include "DreamSkillEffectPlayer.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

bool UDreamSkillPresentationComponent::SetMix(APlayerController* Viewer, const FDreamSkillMix& Mix)
{
	if (!IsValid(Viewer) || Viewer->GetWorld() != GetWorld() || !Viewer->IsLocalPlayerController() ||
		!FMath::IsFinite(Mix.Sound) || !FMath::IsFinite(Mix.Music) || !FMath::IsFinite(Mix.Duck) ||
		Mix.Sound < 0 || Mix.Music < 0 || Mix.Duck < 0 || Mix.Duck > 1) { return false; }
	Mixes.Add(Viewer, Mix);
	for (const auto& Entry : LocalViews)
	{
		if (Entry.Controller == Viewer && Entry.Effects && Entry.Playback->IsPlaying() && EffectTime >= 0)
		{
			const auto Effects = Entry.Effects;
			Effects->Sample(EffectTime, Entry.Space && Entry.Space->Status().bShown, Mix);
			break;
		}
	}
	return true;
}

FDreamSkillEffectStatus UDreamSkillPresentationComponent::EffectStatus(APlayerController* Viewer) const
{
	for (const auto& Entry : LocalViews)
	{
		if (Entry.Controller == Viewer && Entry.Effects && Entry.Playback->IsPlaying())
		{
			auto Result = Entry.Effects->Status();
			if (!Result.bRealm && Battlefield) { Battlefield->Count(Result); }
			return Result;
		}
	}
	return {};
}

void UDreamSkillPresentationComponent::SampleEffects(int32 LocalMs)
{
	const auto All = Tracks;
	if (!All || LocalMs < EffectTime || bSuppressed) { return; }
	EffectTime = LocalMs;
	const auto Views = LocalViews;
	const auto* Game = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	// World lights and translucent primitives are shared. Require all local viewers to participate
	// in the battlefield shot, with the strictest budget. Screens and voices remain per viewer.
	bool bShared = Game && Views.Num() > 0 && Views.Num() == Game->GetNumLocalPlayers();
	bool bBudget = false;
	for (const auto& Entry : Views)
	{
		if (Tracks != All || EffectTime != LocalMs) { return; }
		if (!Entry.Effects || !Entry.Controller.IsValid() || !Entry.Playback->IsPlaying())
		{
			if (Entry.Effects) { Entry.Effects->Stop(); }
			bShared = false;
			continue;
		}
		const bool bInside = Entry.Space && Entry.Space->Status().bShown;
		Entry.Effects->Sample(LocalMs, bInside, Mixes.FindRef(Entry.Controller));
		bShared &= !bInside && Entry.Playback->IsPlaying();
		bBudget |= Entry.bLowBudget;
	}
	if (Tracks != All || EffectTime != LocalMs) { return; }
	if (!bShared)
	{
		if (auto Released = MoveTemp(Battlefield)) { Released->Stop(); }
		return;
	}
	if (!Battlefield) { Battlefield = MakeShared<FDreamSkillBattlefieldFX>(); }
	const auto PlayerFX = Battlefield;
	PlayerFX->Apply(*All, LocalMs, bBudget, LiveRoles(), Assets);
}

void UDreamSkillPresentationComponent::RetireEffects()
{
	if (!Tracks || bSuppressed) { return; }
	const auto Views = LocalViews;
	const auto All = Tracks;
	for (const auto& Entry : Views)
	{
		if (Tracks != All) { return; }
		if (!Entry.Effects) { continue; }
		if (!Entry.Controller.IsValid() || !Entry.Playback->IsPlaying())
		{
			if (auto Released = MoveTemp(Battlefield)) { Released->Stop(); }
			Entry.Effects->Stop();
		}
		else if (Entry.Space && Entry.Space->Status().bFallback && Entry.Effects->WasShowingRealm())
		{
			SampleEffects(EffectTime);
			return;
		}
	}
}

void UDreamSkillPresentationComponent::ClearEffects()
{
	Tracks.Reset();
	EffectTime = INDEX_NONE;
	const auto Views = LocalViews;
	if (auto Released = MoveTemp(Battlefield)) { Released->Stop(); }
	for (const auto& Entry : Views) { if (Entry.Effects) { Entry.Effects->Stop(); } }
}
