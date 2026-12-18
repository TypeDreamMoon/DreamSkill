// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillStageShot.h"
#include "Camera/CameraActor.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"

#if DSK_WITH_STAGE
#include "DreamStageAsset.h"
#include "DreamStageDirector.h"
#include "DreamStageArbiter.h"
#include <cmath>
#endif

FDreamSkillStageShot::~FDreamSkillStageShot() { Stop(); }

bool FDreamSkillStageShot::Start(AActor* Host, const UDataAsset* Asset, const TMap<FName, TWeakObjectPtr<AActor>>& Roles, bool bHostCamera)
{
#if DSK_WITH_STAGE
	const auto* Source = Cast<UDreamStageAsset>(Asset);
	if (!Source || !IsValid(Host) || !Host->GetWorld() || Director.IsValid()) { return false; }
	auto* PC = Cast<APlayerController>(Host);
	if (bHostCamera && (!PC || !PC->IsLocalController())) { return false; }
	FDnaStageData Shots = Source->GetStage();
	if (Shots.bLineRelative || Shots.Duration <= 0 || Shots.Entries.IsEmpty() || !Shots.Restore.IsEmpty()) { return false; }
	for (const auto& Entry : Shots.Entries)
	{
		if (Entry.Track != EDnaStageTrack::Camera || DreamStage::IsDnaStageCue(Entry)) { return false; }
	}
	// The local view handles the return blend using the action clock. Never start a second
	// real-time return on the PlayerCameraManager or end a replacement camera.
	if (bHostCamera)
	{
		Shots.Entries.RemoveAll([](const FDnaStageEntry& E) { return E.Verb == EDnaStageVerb::BlendBack; });
		if (Shots.Entries.IsEmpty() || Shots.Entries[0].Start != 0.f || Shots.Entries[0].Verb != EDnaStageVerb::Cut) { return false; }
	}
	auto* Player = NewObject<UDreamStageDirector>(Host, NAME_None, RF_Transient);
	Player->bManualAdvance = true;
	Player->RegisterComponent();
	Director = Player;
	for (const auto& Role : Roles)
	{
		if (auto* Actor = Role.Value.Get(); Actor && Actor->GetWorld() == Host->GetWorld()) { Player->BindActor(Role.Key, Actor); }
	}
	AActor* Before = PC ? PC->GetViewTarget() : nullptr;
	Number = Player->Play(Shots);
	if (!Valid()) { Stop(); return false; }
	if (bHostCamera)
	{
		auto* Shot = Cast<ACameraActor>(PC->GetViewTarget());
		if (!Shot || Shot == Before || Shot->GetOwner() != Host) { Stop(); return false; }
		OwnedCamera = Shot;
	}
	return true;
#else
	return false;
#endif
}

ACameraActor* FDreamSkillStageShot::Camera() const { return OwnedCamera.Get(); }

bool FDreamSkillStageShot::Valid() const
{
#if DSK_WITH_STAGE
	const auto* Player = Cast<UDreamStageDirector>(Director.Get());
	return Player && Number && Player->GetPlayNumber() == Number;
#else
	return false;
#endif
}

bool FDreamSkillStageShot::Advance(int32 TimeMs)
{
#if DSK_WITH_STAGE
	if (!Valid()) { return false; }
	auto* Player = CastChecked<UDreamStageDirector>(Director.Get());
	const float Target = TimeMs * .001f;
	const float Delta = Target - Player->GetSeconds();
	if (Delta > 0.f) { Player->Advance(Player->GetSeconds() + Delta < Target ? std::nextafter(Delta, Target) : Delta); }
	return Valid();
#else
	return false;
#endif
}

bool FDreamSkillStageShot::Sample(const UDataAsset* Asset, FMinimalViewInfo& InOut) const
{
#if DSK_WITH_STAGE
	const auto* Source = Cast<UDreamStageAsset>(Asset);
	if (!Valid() || !Source) { return false; }
	const auto* Player = CastChecked<UDreamStageDirector>(Director.Get());
	const auto& Pose = Player->GetPose().Camera;
	bool bMissing = false;
	if (!Pose.bActive) { return false; }
	InOut = DreamStage::EvaluateDnaStageView(Source->GetStage(), Pose, InOut, [&](FName Name)
	{
		auto* Actor = Player->ResolveActor(Name);
		if (!IsValid(Actor) || Actor->GetWorld() != Player->GetWorld()) { bMissing = true; return static_cast<AActor*>(nullptr); }
		return Actor;
	});
	return !bMissing;
#else
	return false;
#endif
}

void FDreamSkillStageShot::Stop()
{
#if DSK_WITH_STAGE
	auto* Player = Cast<UDreamStageDirector>(Director.Get());
	Director.Reset();
	OwnedCamera.Reset();
	if (Player && !Player->IsBeingDestroyed())
	{
		if (Number && Player->GetPlayNumber() == Number)
		{
			// FDreamSkillLocalView restores only the camera it still owns.
			if (auto* World = Player->GetWorld())
			{
				if (auto* Arbiter = World->GetSubsystem<UDreamStageArbiter>()) { Arbiter->ReleaseView(Player, false); }
			}
			Player->StopPlay(Number);
		}
		if (IsValid(Player) && !Player->IsPlaying() && !Player->IsBeingDestroyed()) { Player->DestroyComponent(); }
	}
	Number = 0;
#endif
}
