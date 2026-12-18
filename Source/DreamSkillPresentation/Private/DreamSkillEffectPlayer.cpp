// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillEffectPlayer.h"
#include "DreamSkillPresentationComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Camera/CameraTypes.h"
#include "GameFramework/PlayerController.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Playback
{
	using K = EDreamSkillEffectKind;
	using L = EDreamSkillEffectLayer;

	static bool Visible(const FDreamSkillEffect& E, int32 Ms, bool bLow, bool bInside)
	{
		return Ms >= E.StartMs && Ms < E.EndMs && (!bLow || E.bBudget) &&
			(E.Layer == L::Both || (E.Layer == L::Realm) == bInside);
	}
}

void FDreamSkillBattlefieldFX::Apply(const TArray<FDreamSkillEffect>& Clips, int32 Ms, bool bBudget,
	const TMap<FName, AActor*>& Actors, const TMap<FName, TObjectPtr<UObject>>& Assets)
{
	using namespace UE::DreamSkill::Playback;
	if (bBusy || bClosed) { return; }
	bBusy = true;
	ON_SCOPE_EXIT { bBusy = false; if (bClosed) { Stop(); } };
	TMap<TWeakObjectPtr<AActor>, TArray<FDreamSkillEffect>> Groups;
	for (const auto& E : Clips)
	{
		if ((E.Kind == K::Light || E.Kind == K::Niagara) && Visible(E, Ms, bBudget, false))
		{
			if (auto* Actor = Actors.FindRef(E.Role)) { Groups.FindOrAdd(Actor).Add(E); }
		}
	}
	for (auto It = Active.CreateIterator(); It; ++It)
	{
		if (!Groups.Contains(It.Key())) { It.Value()->Stop(); It.RemoveCurrent(); }
	}
	for (const auto& Entry : Groups)
	{
		if (bClosed) { return; }
		auto& Player = Active.FindOrAdd(Entry.Key);
		if (!Player) { Player = MakeShared<FDreamSkillSceneFX>(); }
		Player->Apply(Entry.Key.Get(), Entry.Value, Ms, Assets);
	}
}

void FDreamSkillBattlefieldFX::Count(FDreamSkillEffectStatus& Status) const
{
	for (const auto& Entry : Active)
	{
		Status.Particles += Entry.Value->Particles();
		Status.Lights += Entry.Value->Lights();
	}
}

void FDreamSkillBattlefieldFX::Stop()
{
	bClosed = true;
	if (bBusy) { return; }
	auto Released = MoveTemp(Active);
	for (const auto& Entry : Released) { Entry.Value->Stop(); }
}

FDreamSkillEffectPlayer::FDreamSkillEffectPlayer(UDreamSkillPresentationComponent* Component, APlayerController* Local,
	TSharedRef<const TArray<FDreamSkillEffect>> Tracks, bool bLow)
	: Owner(Component), Viewer(Local), Clips(MoveTemp(Tracks)), bBudget(bLow)
{
}

bool FDreamSkillEffectPlayer::Active(const FDreamSkillEffect& Clip, int32 Ms, bool bInside) const
{
	return UE::DreamSkill::Playback::Visible(Clip, Ms, bBudget, bInside);
}

void FDreamSkillEffectPlayer::BeforeCapture(AActor* Proxy, UTextureRenderTarget2D* Output, int32 Ms, FMinimalViewInfo& POV)
{
	using namespace UE::DreamSkill::Playback;
	auto* Host = Owner.Get();
	if (bClosed || bBusy || !Host || !Viewer.IsValid() || !IsValid(Proxy) || Proxy->GetWorld() == Host->GetWorld()) { return; }
	bBusy = true;
	ON_SCOPE_EXIT { bBusy = false; if (bClosed) { Clear(); } };
	if (!bRealm) { Screen.Stop(); }
	bRealm = true;
	Grades = 0;
	TArray<FDreamSkillEffect> LightsAndFX, Materials, Filters;
	for (const auto& E : *Clips)
	{
		if (!Active(E, Ms, true)) { continue; }
		switch (E.Kind)
		{
		case K::Light:
			if (E.Parameter == TEXT("Environment"))
			{
				// The outgoing capture is a value. Never mutate a global volume, sky or shared material.
				auto& PP = POV.PostProcessSettings;
				const float Weight = FMath::Clamp(E.Weight(Ms) * E.Strength, 0.f, 1.f);
				if (Weight <= 0.f) { break; }
				const auto Base = PP.bOverride_SceneColorTint ? PP.SceneColorTint : FLinearColor::White;
				PP.bOverride_SceneColorTint = true;
				PP.SceneColorTint = Base * FMath::Lerp(FLinearColor::White, E.Color, Weight);
				if (POV.PostProcessBlendWeight <= 0.f) { POV.PostProcessBlendWeight = 1.f; }
				++Grades;
				break;
			}
			[[fallthrough]];
		case K::Niagara: LightsAndFX.Add(E); break;
		case K::Screen: Filters.Add(E); break;
		case K::Material: Materials.Add(E); break;
		default: break;
		}
	}
	Material.Apply(Cast<UPoseableMeshComponent>(Proxy->GetRootComponent()), Materials, Ms, Host->Assets);
	Scene.Apply(Proxy, LightsAndFX, Ms, Host->Assets);
	if (!bClosed && IsValid(Proxy)) { Screen.Apply(Proxy->GetWorld(), Viewer.Get(), true, Filters, Ms, Output); }
}

void FDreamSkillEffectPlayer::LeaveRealm()
{
	if (!bRealm) { return; }
	bRealm = false;
	Grades = 0;
	Screen.Stop();
	Material.Stop();
	Scene.Stop();
}

void FDreamSkillEffectPlayer::Sample(int32 Ms, bool bShown, const FDreamSkillMix& Mix)
{
	using namespace UE::DreamSkill::Playback;
	if (bBusy || bClosed || Ms < Time) { return; }
	if (!Owner.IsValid() || !Viewer.IsValid()) { Stop(); return; }
	bBusy = true;
	ON_SCOPE_EXIT { bBusy = false; if (bClosed) { Clear(); } };
	Time = Ms;
	bLastShown = bShown;
	bMuted = Mix.bMuted;
	if (!bShown) { LeaveRealm(); }
	TArray<FDreamSkillEffect> Sounds, Filters;
	for (const auto& E : *Clips)
	{
		if (!Active(E, Ms, bShown)) { continue; }
		if (E.Kind == K::Sound || E.Kind == K::Music) { Sounds.Add(E); }
		if (!bShown && E.Kind == K::Screen) { Filters.Add(E); }
	}
	if (!bShown) { Screen.Apply(Owner->GetWorld(), Viewer.Get(), false, Filters, Ms); }
	if (!bClosed) { Audio.Apply(Viewer.Get(), Sounds, Ms, Owner->Assets, Mix); }
}

void FDreamSkillEffectPlayer::Stop()
{
	bClosed = true;
	if (!bBusy) { Clear(); }
}

void FDreamSkillEffectPlayer::Clear()
{
	Audio.Stop();
	Screen.Stop();
	Material.Stop();
	Scene.Stop();
	bRealm = false;
	Grades = 0;
}

FDreamSkillEffectStatus FDreamSkillEffectPlayer::Status() const
{
	FDreamSkillEffectStatus Out;
	Out.TimeMs = Time;
	Out.bRealm = bRealm;
	Out.bMuted = bMuted;
	Out.Particles = Scene.Particles();
	Out.Lights = Scene.Lights();
	Out.Environment = Grades;
	Out.MaterialSlots = Material.Num();
	Out.Screen = Screen.Num();
	Out.Voices = Audio.Num();
	return Out;
}
