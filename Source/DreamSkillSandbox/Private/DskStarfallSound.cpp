// Copyright DreamMoon. All Rights Reserved.

#include "DskStarfallSound.h"
#include "DreamSkillPresentationComponent.h"
#include "Sound/SoundGenerator.h"

namespace UE::DreamSkill::Sandbox::Starfall
{
	using EPart = UDskStarfallSound::EPart;
	static constexpr int32 SampleRateHz = 48000;

	static float Theme(float T)
	{
		// A sustained open fifth under a bell figure that resolves on the release at 2.6 s.
		constexpr float Notes[] = {293.66f, 440.f, 659.25f, 698.46f, 880.f, 659.25f, 587.33f,
			523.25f, 392.f, 587.33f, 880.f, 1108.73f, 1318.51f, 1174.66f};
		float Result = .13f * FMath::Sin(UE_TWO_PI * 146.83f * T) + .08f * FMath::Sin(UE_TWO_PI * 220.f * T);
		const int32 Last = FMath::Min(int32(UE_ARRAY_COUNT(Notes)) - 1, FMath::FloorToInt(T * 5.f));
		for (int32 I = FMath::Max(0, Last - 4); I <= Last; ++I)
		{
			const float Age = FMath::Max(0.f, T - I * .2f);
			const float Phase = UE_TWO_PI * Notes[I] * Age;
			const float Bell = FMath::Sin(Phase) + .23f * FMath::Sin(Phase * 2.01f) + .08f * FMath::Sin(Phase * 3.97f);
			Result += .2f * Bell * FMath::Min(1.f, 200.f * Age) * FMath::Exp(-6.f * Age);
		}
		return Result;
	}

	static float Synthesize(EPart Part, int32 Frame)
	{
		const float T = float(Frame) / SampleRateHz;
		if (Part == EPart::Theme) { return Theme(T); }
		// Frame-indexed noise gives a seek exactly the same transient as uninterrupted playback.
		uint32 Hash = uint32(Frame) * 747796405u + 2891336453u;
		Hash = (Hash ^ (Hash >> 16)) * 2246822519u;
		const float Noise = float(Hash >> 8) / 8388608.f - 1.f;
		if (Part == EPart::Charge)
		{
			const float Phase = UE_TWO_PI * (185.f * T + 455.f * T * T);
			return (.12f + .24f * T) * (FMath::Sin(Phase) + .38f * FMath::Sin(1.501f * Phase) + .13f * Noise);
		}
		// A falling bass hit, a short noise attack and a high metallic tail.
		const float Phase = UE_TWO_PI * (55.f * T + 6.f * (1.f - FMath::Exp(-30.f * T)));
		return .52f * FMath::Sin(Phase) * FMath::Exp(-5.f * T) + .29f * Noise * FMath::Exp(-24.f * T)
			+ .14f * FMath::Sin(UE_TWO_PI * 1174.66f * T) * FMath::Exp(-7.f * T);
	}

	class FStarfallGenerator final : public ISoundGenerator
	{
	public:
		FStarfallGenerator(EPart InPart, float Duration, float Offset)
			: Part(InPart), End(FMath::RoundToInt(Duration * SampleRateHz)),
			  Frame(FMath::Clamp(FMath::RoundToInt(Offset * SampleRateHz), 0, End)) {}

		virtual int32 GetNumChannels() const override { return 1; }
		virtual bool IsFinished() const override { return Frame >= End; }
		virtual int32 OnGenerateAudio(float* OutAudio, int32 NumSamples) override
		{
			const int32 Count = FMath::Min(End - Frame, NumSamples);
			for (int32 I = 0; I < Count; ++I, ++Frame)
			{
				const float Edge = FMath::Min3(1.f, Frame / 96.f, (End - Frame) / 960.f);
				OutAudio[I] = Synthesize(Part, Frame) * Edge;
			}
			FMemory::Memzero(OutAudio + Count, (NumSamples - Count) * sizeof(float));
			return Count;
		}

	private:
		EPart Part;
		int32 End;
		int32 Frame;
	};

	void BindSound(UDreamSkillPresentationComponent& Show)
	{
		auto Bind = [&](FName Key, EPart Part, float Seconds)
		{
			auto* Wave = NewObject<UDskStarfallSound>(&Show, NAME_None, RF_Transient);
			Wave->Part = Part;
			Wave->NumChannels = 1;
			Wave->SetSampleRate(SampleRateHz);
			Wave->Duration = Seconds;
			Wave->bLooping = false;
			Show.Assets.Add(Key, Wave);
		};
		Bind(TEXT("StarTheme"), EPart::Theme, 3.4f);
		Bind(TEXT("ChargeSFX"), EPart::Charge, .86f);
		Bind(TEXT("ImpactSFX"), EPart::Impact, .8f);
	}
}

ISoundGeneratorPtr UDskStarfallSound::CreateSoundGenerator(const FSoundGeneratorInitParams& Params)
{
	return MakeShared<UE::DreamSkill::Sandbox::Starfall::FStarfallGenerator, ESPMode::ThreadSafe>(Part, Duration, Params.StartTime);
}
