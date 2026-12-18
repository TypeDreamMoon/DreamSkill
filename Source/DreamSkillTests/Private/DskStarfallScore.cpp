// Copyright DreamMoon. All Rights Reserved.

#include "DskStarfallEffects.h"
#include "DskStarfallSound.h"
#include "DreamSkillPresentationComponent.h"
#include "Audio.h"
#include "Misc/FileHelper.h"
#include "Sound/SoundGenerator.h"

bool UE::DreamSkill::Tests::Starfall::WriteScore(const UDreamSkillPresentationComponent& Show,
	const FDreamSkillAction& Action, const FString& Filename)
{
	// Film capture advances by sampled action milliseconds and may wait multiple host frames
	// for each screenshot. Render the same generators against that clock, never wall time.
	constexpr int32 Rate = 48000;
	constexpr int32 PerMs = Rate / 1000;
	if (Action.DurationMs != 3600) { return false; }
	TArray<float> Mix;
	Mix.SetNumZeroed(Action.DurationMs * PerMs);
	TBitArray<> Foreground(false, Action.DurationMs);
	const FDreamSkillMix Gains;
	int32 Voices = 0;
	for (auto Kind : {EDreamSkillEffectKind::Sound, EDreamSkillEffectKind::Music})
	{
		const bool bMusic = Kind == EDreamSkillEffectKind::Music;
		for (const auto& E : Action.Effects)
		{
			if (E.Kind != Kind) { continue; }
			auto* Wave = Cast<UDskStarfallSound>(Show.Assets.FindRef(E.Asset).Get());
			if (!Wave || E.Rate != 1.f || E.Layer != EDreamSkillEffectLayer::Both ||
				E.StartMs < 0 || E.EndMs > Action.DurationMs || E.StartMs >= E.EndMs) { return false; }
			FSoundGeneratorInitParams Params{};
			Params.SampleRate = Rate;
			Params.NumChannels = 1;
			auto Generator = Wave->CreateSoundGenerator(Params);
			if (!Generator) { return false; }
			for (int32 Ms = E.StartMs; Ms < E.EndMs; ++Ms)
			{
				float Samples[PerMs] = {};
				if (Generator->GetNextBuffer(Samples, PerMs) != PerMs) { return false; }
				float Gain = E.Weight(Ms) * E.Strength * (bMusic ? Gains.Music : Gains.Sound);
				if (bMusic && Foreground[Ms]) { Gain *= Gains.Duck; }
				else if (!bMusic && Gain > 0.f) { Foreground[Ms] = true; }
				for (int32 I = 0; I < PerMs; ++I) { Mix[Ms * PerMs + I] += Samples[I] * Gain; }
			}
			++Voices;
		}
	}
	if (Voices != 3) { return false; }
	TArray<int16> PCM;
	PCM.Reserve(Mix.Num());
	float Peak = 0.f;
	for (const float Sample : Mix)
	{
		if (!FMath::IsFinite(Sample) || FMath::Abs(Sample) >= 1.f) { return false; }
		Peak = FMath::Max(Peak, FMath::Abs(Sample));
		PCM.Add(int16(FMath::RoundToInt(Sample * 32767.f)));
	}
	TArray<uint8> WaveFile;
	SerializeWaveFile(WaveFile, reinterpret_cast<const uint8*>(PCM.GetData()), PCM.Num() * sizeof(int16), 1, Rate);
	return Peak > .01f && FFileHelper::SaveArrayToFile(WaveFile, *Filename, &IFileManager::Get(), FILEWRITE_NoReplaceExisting);
}
