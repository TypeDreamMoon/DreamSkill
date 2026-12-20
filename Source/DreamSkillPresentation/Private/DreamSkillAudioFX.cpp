// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillAudioFX.h"
#include "DreamSkillEffects.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"

void FDreamSkillAudioFX::FVoice::Release()
{
	if (auto* Component = Audio.Get())
	{
		Component->Stop();
		Component->DestroyComponent();
	}
	Audio.Reset();
	PreviewOwner.Reset();
}

FDreamSkillAudioFX::~FDreamSkillAudioFX()
{
	Stop();
}

void FDreamSkillAudioFX::Stop()
{
	for (auto& Entry : Voices) { Entry.Value.Release(); }
	Voices.Reset();
	LastMs = INDEX_NONE;
}

int32 FDreamSkillAudioFX::Num() const
{
	int32 Count = 0;
	for (const auto& Entry : Voices)
	{
		const auto* Audio = Entry.Value.Audio.Get();
		if (Audio && Audio->IsPlaying()) { ++Count; }
	}
	return Count;
}

void FDreamSkillAudioFX::Apply(APlayerController* Viewer, const TArray<FDreamSkillEffect>& Effects, int32 TimeMs,
	const TMap<FName, TObjectPtr<UObject>>& Assets, const FDreamSkillMix& Mix)
{
	UWorld* World = IsValid(Viewer) ? Viewer->GetWorld() : nullptr;
	if (Mix.bMuted || Effects.IsEmpty() || !World || World->bIsTearingDown || !World->bAllowAudioPlayback ||
		Viewer->IsActorBeingDestroyed() || !Viewer->IsLocalPlayerController() || Viewer->GetNetMode() == NM_DedicatedServer)
	{
		Stop();
		return;
	}

	Sample(Viewer, World->GetAudioTimeSeconds(), Effects, TimeMs, Assets, Mix);
}

void FDreamSkillAudioFX::Preview(const TArray<FDreamSkillEffect>& Effects, int32 TimeMs,
	const TMap<FName, TObjectPtr<UObject>>& Assets, const FDreamSkillMix& Mix)
{
	if (Mix.bMuted || Effects.IsEmpty() || !GEngine || !GEngine->UseSound() || !GEngine->GetMainAudioDeviceRaw())
	{
		Stop();
		return;
	}
	Sample(nullptr, FPlatformTime::Seconds(), Effects, TimeMs, Assets, Mix);
}

void FDreamSkillAudioFX::Sample(APlayerController* Viewer, double Clock, const TArray<FDreamSkillEffect>& Effects,
	int32 TimeMs, const TMap<FName, TObjectPtr<UObject>>& Assets, const FDreamSkillMix& Mix)
{
	// Compare clocks, not successive action samples. A slow host frame alone is not a seek.
	const double Origin = Clock - TimeMs * .001;
	constexpr double SeekToleranceSeconds = .12;
	if (TimeMs < LastMs || (TimeMs != LastMs && FMath::Abs(Origin - OriginSeconds) > SeekToleranceSeconds)) { Stop(); }
	if (Voices.IsEmpty()) { OriginSeconds = Origin; }
	LastMs = TimeMs;

	auto Play = [&](const FDreamSkillEffect& Clip, float Gain)
	{
		if (Clip.Id.IsNone() || !FMath::IsFinite(Clip.Rate) || Clip.Rate <= 0.f) { return false; }
		const float Volume = Gain * Clip.Strength * Clip.Weight(TimeMs);
		if (!FMath::IsFinite(Volume) || Volume <= 0.f) { return false; }
		auto* Sound = Cast<USoundBase>(Assets.FindRef(Clip.Asset).Get());
		if (!IsValid(Sound) || !Sound->IsPlayable()) { return false; }

		float Offset = (TimeMs - Clip.StartMs) * .001f * Clip.Rate;
		if (!FMath::IsFinite(Offset)) { return false; }
		if (Sound->IsLooping())
		{
			// A looping wave's GetDuration() reports infinity. Duration is the underlying period.
			const auto* Wave = Cast<USoundWave>(Sound);
			if (Wave && Wave->Duration > 0.f) { Offset = FMath::Fmod(Offset, Wave->Duration); }
		}
		else if (Sound->GetDuration() > 0.f && Offset >= Sound->GetDuration()) { return false; }

		const bool bMusic = Clip.Kind == EDreamSkillEffectKind::Music;
		FVoice& Voice = Voices.FindOrAdd(Clip.Id);
		UAudioComponent* Audio = Voice.Audio.Get();
		if (Audio && (Audio->GetOwner() != Viewer || Voice.PreviewOwner.IsValid() != (Viewer == nullptr) ||
			Audio->GetSound() != Sound || Audio->bIsMusic != bMusic ||
			Voice.StartMs != Clip.StartMs || Audio->PitchMultiplier != Clip.Rate))
		{
			Voice.Release();
			Audio = nullptr;
		}
		if (!Audio)
		{
			if (Viewer)
			{
				Audio = UGameplayStatics::CreateSound2D(Viewer, Sound, Volume, Clip.Rate, Offset, nullptr, false, false);
				if (!Audio) { return false; }
				Audio->bStopWhenOwnerDestroyed = true;
				Audio->bIsUISound = false;
			}
			else
			{
				// The simulation deliberately disables world audio. A standalone component routes to
				// the main device and never replaces another editor tool's preview component.
				Audio = NewObject<UAudioComponent>(GetTransientPackage(), NAME_None, RF_Transient);
				Voice.PreviewOwner.Reset(Audio);
				Audio->bIsPreviewSound = true;
				Audio->bIsUISound = true;
				Audio->bAllowSpatialization = false;
				Audio->SetSound(Sound);
				Audio->SetVolumeMultiplier(Volume);
				Audio->SetPitchMultiplier(Clip.Rate);
			}
			Audio->bIsMusic = bMusic;
			Voice.Audio = Audio;
			Voice.StartMs = Clip.StartMs;
			Audio->Play(Offset);
		}
		else if (Audio->VolumeMultiplier != Volume) { Audio->SetVolumeMultiplier(Volume); }
		// Retain a finished component until the clip leaves the sample to avoid retriggering one-shots.
		Voice.bKeep = true;
		return Audio->IsPlaying();
	};

	// Only successfully playing foreground clips duck this viewer's music, once regardless of overlap.
	bool bForeground = false;
	for (const auto& Clip : Effects)
	{
		if (Clip.Kind == EDreamSkillEffectKind::Sound && Play(Clip, Mix.Sound)) { bForeground = true; }
	}
	const float Duck = bForeground && FMath::IsFinite(Mix.Duck) ? FMath::Clamp(Mix.Duck, 0.f, 1.f) : 1.f;
	for (const auto& Clip : Effects)
	{
		if (Clip.Kind == EDreamSkillEffectKind::Music) { Play(Clip, Mix.Music * Duck); }
	}
	for (auto It = Voices.CreateIterator(); It; ++It)
	{
		FVoice& Voice = It.Value();
		if (!Voice.bKeep)
		{
			Voice.Release();
			It.RemoveCurrent();
		}
		else { Voice.bKeep = false; }
	}
}
