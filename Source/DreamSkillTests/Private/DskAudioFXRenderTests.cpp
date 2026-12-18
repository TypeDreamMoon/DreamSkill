// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillAudioFX.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillEffects.h"
#include "DreamSkillPresentationComponent.h"
#include "DskStarfallSound.h"
#include "AudioDevice.h"
#include "AudioThread.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "ISubmixBufferListener.h"
#include "Misc/AutomationTest.h"
#include "Sound/SoundGenerator.h"
#include "Tests/AutomationCommon.h"

namespace UE::DreamSkill::Tests::AudioFX
{
	// Only installed on the non-realtime renderer. No recording, external device or file output.
	class FStarfallMeter final : public ISubmixBufferListener
	{
	public:
		virtual bool IsRenderingAudio() const override { return true; }
		virtual void OnNewSubmixBuffer(const USoundSubmix*, float* Data, int32 Count, int32 Channels, int32 Rate, double) override
		{
			for (int32 I = 0; I < Count; ++I)
			{
				Peak = FMath::Max(Peak, FMath::Abs(Data[I]));
				bFinite &= FMath::IsFinite(Data[I]);
			}
			Seconds += double(Count) / Channels / Rate;
		}

		float Measure(FAudioDevice& Device, double Window)
		{
			Peak = 0.f;
			Seconds = 0.;
			for (int32 I = 0; I < 120 && Seconds < Window; ++I)
			{
				Device.Update(true);
				FAudioCommandFence Fence;
				Fence.BeginFence();
				Fence.Wait();
			}
			return bFinite && Seconds >= Window ? Peak : -1.f;
		}

	private:
		double Seconds = 0.;
		float Peak = 0.f;
		bool bFinite = true;
	};

	static bool VerifySeek(UDskStarfallSound& Wave)
	{
		FSoundGeneratorInitParams Params{};
		Params.SampleRate = 48000.f;
		Params.NumChannels = 1;
		auto Full = Wave.CreateSoundGenerator(Params);
		Params.StartTime = .01f;
		auto Late = Wave.CreateSoundGenerator(Params);
		float Reference[736], Segment[256];
		return Full && Late && Full->GetNextBuffer(Reference, 736) == 736 && Late->GetNextBuffer(Segment, 256) == 256 &&
			FMemory::Memcmp(Reference + 480, Segment, sizeof(Segment)) == 0;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStarfallRender, "DreamSkillAudio.StarfallRender",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FStarfallRender::RunTest(const FString&)
	{
		FTestWorldWrapper Fixture;
		if (!Fixture.CreateTestWorld(EWorldType::Game) || !Fixture.BeginPlayInTestWorld())
		{
			Fixture.ForwardErrorMessages(this);
			return false;
		}
		UWorld* World = Fixture.GetTestWorld();
		FAudioDevice* Device = World->GetAudioDeviceRaw();
		if (!TestTrue(TEXT("Run with -DeterministicAudio on an isolated non-realtime device"),
			Device && Device->IsNonRealtime())) { return false; }
		auto* Viewer = World->SpawnActor<APlayerController>();
		if (!TestNotNull(TEXT("Local viewer"), Viewer)) { return false; }
		Viewer->SetAsLocalPlayerController();
		auto* Show = NewObject<UDreamSkillPresentationComponent>(Viewer);
		Starfall::BindSound(*Show);
		auto Meter = MakeShared<FStarfallMeter, ESPMode::ThreadSafe>();
		Device->RegisterSubmixBufferListener(Meter, Device->GetMainSubmixObject());
		FDreamSkillAudioFX Player;
		auto Silence = [&](const TCHAR* Label)
		{
			Meter->Measure(*Device, .2); // Allow the mixer's short stop fade and queued blocks to drain.
			const float Peak = Meter->Measure(*Device, .1);
			AddInfo(FString::Printf(TEXT("%s peak %.8f"), Label, Peak));
			TestTrue(Label, Player.Num() == 0 && Peak >= 0.f && Peak < .00001f);
		};
		Silence(TEXT("Baseline"));
		auto Check = [&](FName Key, int32 DurationMs, EDreamSkillEffectKind Kind)
		{
			auto* Wave = Cast<UDskStarfallSound>(Show->Assets.FindRef(Key).Get());
			if (!TestTrue(TEXT("Correct duration and sample-exact seek"), Wave && Wave->IsSeekable() &&
				FMath::RoundToInt(Wave->GetDuration() * 1000.f) == DurationMs && VerifySeek(*Wave))) { return; }
			FDreamSkillEffect Clip;
			Clip.Id = Clip.Asset = Key;
			Clip.Kind = Kind;
			Clip.EndMs = DurationMs;
			Player.Apply(Viewer, {Clip}, 50, Show->Assets, {});
			const float Peak = Meter->Measure(*Device, .25);
			AddInfo(FString::Printf(TEXT("%s peak %.8f"), *Key.ToString(), Peak));
			TestTrue(TEXT("Offline mixer received a non-silent signal"), Peak > .001f);
			FDreamSkillMix Muted;
			Muted.bMuted = true;
			Player.Apply(Viewer, {Clip}, 300, Show->Assets, Muted);
			Silence(TEXT("Muted"));
			Player.Apply(Viewer, {Clip}, 350, Show->Assets, {});
			TestTrue(TEXT("Unmute restores playback"), Meter->Measure(*Device, .18) > .001f);
			Player.Apply(Viewer, {Clip}, DurationMs, Show->Assets, {});
			Silence(TEXT("End"));
		};
		Check(TEXT("StarTheme"), 3400, EDreamSkillEffectKind::Music);
		Check(TEXT("ChargeSFX"), 860, EDreamSkillEffectKind::Sound);
		Check(TEXT("ImpactSFX"), 800, EDreamSkillEffectKind::Sound);
		Device->UnregisterSubmixBufferListener(Meter, Device->GetMainSubmixObject());
		return !HasAnyErrors();
	}
}
#endif
