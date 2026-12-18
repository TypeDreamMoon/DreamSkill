// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillAudioFX.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillEffects.h"
#include "ActiveSound.h"
#include "AudioDevice.h"
#include "AudioThread.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Sound/SoundWave.h"
#include "Tests/AutomationCommon.h"

namespace UE::DreamSkill::Tests::AudioFX
{
	static UAudioComponent* Channel(APlayerController* Viewer, bool bMusic)
	{
		TInlineComponentArray<UAudioComponent*> Components(Viewer);
		for (auto* Audio : Components)
		{
			if (Audio->IsPlaying() && Audio->bIsMusic == bMusic) { return Audio; }
		}
		return nullptr;
	}

	// Inspect the device's own active sounds before the first render tick consumes RequestedStartTime.
	static bool Matches(UAudioComponent* Audio, float Volume, float Offset, float Pitch = 1.f)
	{
		if (!IsValid(Audio) || !Audio->GetAudioDevice() || Audio->bAllowSpatialization) { return false; }
		int32 Found = 0;
		bool bMatch = false;
		Audio->GetAudioDevice()->SendCommandToActiveSounds(Audio->GetAudioComponentID(),
			[&Found, &bMatch, Volume, Offset, Pitch](FActiveSound& Active)
			{
				++Found;
				bMatch = FMath::IsNearlyEqual(Active.VolumeMultiplier, Volume, UE_KINDA_SMALL_NUMBER) &&
					FMath::IsNearlyEqual(Active.RequestedStartTime, Offset, UE_KINDA_SMALL_NUMBER) && FMath::IsNearlyEqual(Active.GetPitch(), Pitch);
			});
		FAudioCommandFence Fence;
		Fence.BeginFence();
		Fence.Wait();
		return Found == 1 && bMatch;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FViewerMix, "DreamSkillAudio.ViewerMix",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FViewerMix::RunTest(const FString&)
	{
		FTestWorldWrapper Fixture;
		if (!Fixture.CreateTestWorld(EWorldType::Game) || !Fixture.BeginPlayInTestWorld())
		{
			Fixture.ForwardErrorMessages(this);
			return false;
		}
		UWorld* World = Fixture.GetTestWorld();
		FAudioDevice* Device = World->GetAudioDeviceRaw();
		if (!TestTrue(TEXT("Requires -DeterministicAudio without -nosound. Never use a speaker device."),
			Device && Device->IsNonRealtime())) { return false; }
		auto* A = World->SpawnActor<APlayerController>();
		auto* B = World->SpawnActor<APlayerController>();
		if (!TestTrue(TEXT("Two controllers"), A && B)) { return false; }
		A->SetAsLocalPlayerController();
		B->SetAsLocalPlayerController();
		auto* Ping = LoadObject<USoundWave>(nullptr, TEXT("/Engine/EngineSounds/1kSineTonePing.1kSineTonePing"));
		auto* Noise = LoadObject<USoundWave>(nullptr, TEXT("/Engine/EngineSounds/WhiteNoise.WhiteNoise"));
		if (!TestTrue(TEXT("Engine wave fixtures"), Ping && Noise)) { return false; }

		FDreamSkillEffect Music;
		Music.Id = TEXT("Bed");
		Music.Kind = EDreamSkillEffectKind::Music;
		Music.Asset = TEXT("Score");
		Music.StartMs = 1200;
		Music.EndMs = 2600;
		Music.Strength = .8f;
		FDreamSkillEffect Hit = Music;
		Hit.Id = TEXT("Impact");
		Hit.Kind = EDreamSkillEffectKind::Sound;
		Hit.Asset = TEXT("Chime");
		Hit.StartMs = 1220;
		Hit.FadeInMs = 60;
		Hit.Strength = .6f;
		Hit.Rate = 1.5f;
		TMap<FName, TObjectPtr<UObject>> Assets;
		Assets.Add(Music.Asset, Ping);
		Assets.Add(Hit.Asset, Ping);
		const TArray<FDreamSkillEffect> Clips{Music, Hit};
		FDreamSkillAudioFX First, Second;
		FDreamSkillMix Mix;
		Mix.Sound = .5f;
		Mix.Music = .75f;
		First.Apply(A, Clips, 1250, Assets, Mix);
		Second.Apply(B, Clips, 1250, Assets, {0.f, .25f});
		TWeakObjectPtr<UAudioComponent> Bed = Channel(A, true);
		TWeakObjectPtr<UAudioComponent> Impact = Channel(A, false);
		TWeakObjectPtr<UAudioComponent> Other = Channel(B, true);
		TestTrue(TEXT("Late join uses pitch-scaled offsets, envelope, separate gains and music ducking"),
			First.Num() == 2 && Matches(Bed.Get(), .3f, .05f) && Matches(Impact.Get(), .15f, .045f, 1.5f));
		TestTrue(TEXT("Muted SFX on viewer two cannot duck music"), Second.Num() == 1 && Matches(Other.Get(), .2f, .05f));

		Mix.Duck = 1.f;
		First.Apply(A, Clips, 1250, Assets, Mix);
		TestTrue(TEXT("Repeated sample changes gain without replay"), Matches(Bed.Get(), .6f, .05f)
			&& Matches(Impact.Get(), .15f, .045f, 1.5f) && First.Num() == 2);
		Mix.Duck = .5f;
		Assets[Hit.Asset] = A;
		First.Apply(A, Clips, 1270, Assets, Mix);
		TestTrue(TEXT("Invalid binding retires sound and restores music"), !Impact.IsValid()
			&& First.Num() == 1 && Matches(Bed.Get(), .6f, .05f));
		Assets[Hit.Asset] = Noise;
		First.Apply(A, Clips, 1280, Assets, Mix);
		TestTrue(TEXT("Recovered binding joins at the current sample"), Matches(Channel(A, false), .3f, .09f, 1.5f)
			&& Matches(Bed.Get(), .3f, .05f));
		Mix.bMuted = true;
		First.Apply(A, Clips, 1280, Assets, Mix);
		TestTrue(TEXT("Mute releases both voices without touching the other viewer"), !Bed.IsValid()
			&& First.Num() == 0 && !Channel(A, false) && Matches(Other.Get(), .2f, .05f));
		Mix.bMuted = false;
		First.Apply(A, Clips, 1300, Assets, Mix);
		TestTrue(TEXT("Unmute seeks to action time"), Matches(Channel(A, true), .3f, .1f));
		First.Apply(A, Clips, 1210, Assets, Mix);
		TestTrue(TEXT("Rewind before SFX restores unducked music"), First.Num() == 1 && Matches(Channel(A, true), .6f, .01f));
		First.Apply(A, Clips, 1800, Assets, Mix);
		TestEqual(TEXT("Past both finite wave durations, neither restarts"), First.Num(), 0);
		Second.Apply(B, {}, 1250, Assets, {});
		TestTrue(TEXT("Skip retires the remaining voice"), !Other.IsValid() && Second.Num() == 0);

		{
			FDreamSkillAudioFX Temporary;
			Temporary.Apply(A, Clips, 1250, Assets, {});
			TestEqual(TEXT("Can resume after skip"), Temporary.Num(), 2);
			Temporary.Apply(B, Clips, 1250, Assets, {});
			TestTrue(TEXT("Controller change transfers no components"), !Channel(A, false) && !Channel(A, true)
				&& Channel(B, false) && Channel(B, true));
		}
		TestTrue(TEXT("Interrupt via destruction retires both channels"), !Channel(B, true) && !Channel(B, false));
		return !HasAnyErrors();
	}
}
#endif
