// Copyright DreamMoon. All Rights Reserved.

#include "CourtScore.h"
#include "Components/AudioComponent.h"
#include "DreamCourt.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Sound/SoundGenerator.h"

namespace UE::GlassCourt
{
	constexpr int32 ScoreRate = 48000;
	constexpr int32 SamplesPerMs = ScoreRate / 1000;
	constexpr int32 StopFadeMs = 30;

	// One resonating partial or a swept band of air. Each has its own noise
	// stream so a different mixer callback size cannot change the performance.
	struct FScoreLayer
	{
		int32 Start, Length;
		float Rise, Fall, Gain, Decay;
		float Left, Right;
		float Step, Bend, Relax;
		float Phase = 0, Low = 0, Band = 0;
		uint32 Noise;

		void Mix(float* Stereo, int32 Offset, int32 Frames)
		{
			const int32 Begin = FMath::Max(Start - Offset, 0);
			const int32 End = FMath::Min(Start + Length - Offset, Frames);
			for (int32 I = Begin; I < End; ++I)
			{
				const int32 Age = Offset + I - Start;
				const float Shape = FMath::Min(1.f, FMath::Min(Age * Rise, (Length - Age - 1) * Fall));
				float Sample;
				if (Noise)
				{
					// State variable band-pass. Air sweeps stay below 5.6 kHz.
					Noise ^= Noise << 13;
					Noise ^= Noise >> 17;
					Noise ^= Noise << 5;
					const float Excitation = (Noise >> 8) * (1.f / 8388608.f) - 1.f;
					Low += (Step + Bend) * Band;
					Band += (Step + Bend) * (Excitation - Low - .65f * Band);
					Sample = Band;
				}
				else
				{
					Sample = FMath::Sin(Phase);
					Phase += Step + Bend;
					if (Phase > UE_PI) { Phase -= UE_TWO_PI; }
				}
				Bend *= Relax;
				const float Value = Sample * Gain * Shape;
				Gain *= Decay;
				Stereo[I*2] += Left * Value;
				Stereo[I*2+1] += Right * Value;
			}
		}
	};

	class FCourtScoreGenerator final : public ISoundGenerator
	{
		TArray<FScoreLayer> Layers;
		int32 Cursor = 0;
		const int32 Duration;
		const int32 Hit;
		const bool bLance;

		// Decay and slide times are e-folding times in ms. Convert the score
		// once. Rendering never allocates or accesses game objects.
		void Layer(int32 At, int32 Ms, int32 Attack, int32 Fade, float Tau, float Amp, float Pan,
			float Hz, float Shift = 0, float Slide = 1, bool bAir = false)
		{
			FScoreLayer& L = Layers.AddDefaulted_GetRef();
			L.Start = At * SamplesPerMs;
			L.Length = Ms * SamplesPerMs;
			L.Rise = 1.f / (Attack * SamplesPerMs);
			L.Fall = 1.f / (Fade * SamplesPerMs);
			L.Decay = FMath::Exp(-1.f / (Tau * SamplesPerMs));
			L.Gain = Amp;
			L.Left = FMath::Sqrt(1 - Pan);
			L.Right = FMath::Sqrt(1 + Pan);
			L.Step = Hz * (UE_TWO_PI / ScoreRate);
			L.Bend = Shift * (UE_TWO_PI / ScoreRate);
			L.Relax = FMath::Exp(-1.f / (Slide * SamplesPerMs));
			L.Noise = bAir ? 0x3c6ef372u * uint32(Layers.Num()) + 1u : 0u;
		}

		void Pluck(int32 At, float Hz, float Amp, float Pan)
		{
			// A bent string, stiff upper partials and a short plectrum click.
			Layer(At, 810, 3, 120, 286, Amp, Pan, Hz, Hz * .028f, 31);
			Layer(At, 530, 2, 80, 166, Amp * .48f, Pan, Hz * 2.006f, Hz * .04f, 19);
			Layer(At, 320, 2, 60, 81, Amp * .32f, Pan, Hz * 3.024f);
			Layer(At, 185, 1, 40, 48, Amp * .21f, Pan, Hz * 5.10f);
			Layer(At, 44, 1, 15, 13, Amp * .95f, Pan, 1450, 3100, 9, true);
		}

		void Bow(int32 At, int32 Ms, float Hz, float Amp)
		{
			for (float Side : { -1.f, 1.f })
			{
				const float Pitch = Hz * (1.f + Side * .004f);
				const int32 Start = At + (Side < 0 ? 0 : 17);
				for (int32 H = 1; H <= 5; ++H)
				{
					Layer(Start, Ms, 143, 155, 2100, Amp/H, Side * .77f, H * Pitch, H * Pitch * -.036f, 74);
				}
			}
		}

		void Drum(int32 At, float Hz, float Amp)
		{
			Layer(At, 610, 4, 105, 172, Amp, 0, Hz, 104, 21);
			Layer(At, 370, 2, 96, 99, Amp * .52f, 0, Hz * 1.59f, 71, 24);
			Layer(At, 210, 2, 56, 57, Amp * .32f, -.21f, Hz * 2.14f, 53, 19);
			Layer(At, 120, 1, 43, 27, Amp, .13f, 465, 3200, 9, true);
		}

		void Steel(int32 At, float Amp)
		{
			// Lance has a low shaft knock and a short, high tine. The blade
			// sustains a beating pair of modes across the stereo image.
			const float Hz = bLance ? 1318.51f : 880.f;
			const float Ring = bLance ? 128.f : 256.f;
			if (bLance) { Drum(At, 148, Amp * 1.7f); }
			Layer(At, 770, 2, 123, Ring, Amp, -.53f, Hz, 33, 43);
			Layer(At+6, 770, 2, 123, Ring, Amp * .78f, .65f, Hz + 6, 33, 43);
			Layer(At, 424, 1, 85, 134, Amp * .58f, .21f, Hz * 2.75f);
			Layer(At, 314, 1, 75, 63, Amp * .33f, -.37f, Hz * 4.21f);
			Layer(At, 141, 1, 40, 32, Amp * 2.1f, .12f, 2910, 2560, 15, true);
		}

		void Sweep(int32 At, int32 Ms, float Amp, float Pan)
		{
			Layer(At, Ms, Ms*2/3, Ms/3, 2400, Amp, Pan, 130, 1590, Ms*.37f, true);
			Layer(At+Ms/4, Ms, Ms/2, Ms/2, 2400, Amp*.7f, -Pan, 320, 4820, Ms*.31f, true);
			Layer(At, Ms, Ms*2/3, Ms/3, 2400, Amp*.36f, 0, 70, 290, Ms*.42f);
		}

		void Zenith()
		{
			// D minor pentatonic. The opening fifth recurs an octave above
			// the drum at the cut, then accelerates into the charge.
			Drum(0, 55, .18f);
			Pluck(12, 146.83f, .097f, -.47f);
			Pluck(158, 220, .076f, .31f);
			Sweep(204, 374, .25f, -.86f);
			Steel(560, .044f);
			Drum(560, 73.42f, .21f);
			Bow(448, 1060, 146.83f, .039f);
			Bow(589, 924, 220, .026f);
			Pluck(578, 440, .088f, .58f);
			Pluck(860, 392, .068f, -.37f);
			Pluck(1007, 349.23f, .075f, .33f);
			Pluck(1301, 261.63f, .07f, -.61f);
			Drum(1340, 109, .114f);
			Drum(1450, 55, .221f);
			Bow(1350, 1020, 110, .048f);
			Bow(1440, 928, 174.61f, .032f);
			Pluck(1450, 293.66f, .094f, -.17f);
			Pluck(1744, 349.23f, .069f, .42f);
			Pluck(1891, 440, .067f, -.55f);
			Pluck(2038, 523.25f, .063f, .52f);
			Pluck(2185, 587.33f, .063f, -.11f);
			Layer(1450, 965, 860, 105, 3500, .18f, -.69f, 3700, -3540, 950, true);
			Layer(1495, 920, 830, 90, 3500, .18f, .69f, 4600, -4390, 880, true);
			Layer(1590, 804, 680, 122, 3000, .067f, 0, 293.66f, -220, 311);
			Drum(2110, 94, .112f);
			Drum(2256, 124, .112f);
			Sweep(2286, 222, .38f, bLance ? -.91f : .91f);
			Steel(2420, .079f);
			// The sound field collapses on the return cut at 2610 ms.
			Impact();
			Pluck(3100, 1174.66f, .022f, .55f);
		}

		void LastWord()
		{
			Pluck(0, 220, .092f, .47f);
			Sweep(11, 234, .32f, -.87f);
			Drum(210, 73.42f, .18f);
			Pluck(219, 293.66f, .086f, -.58f);
			Bow(93, 607, 110, .044f);
			Pluck(418, 349.23f, .079f, .3f);
			Sweep(443, 230, .28f, .79f);
			Steel(630, .075f);
			Drum(630, 127, .157f);
			Impact();
			Sweep(1190, 112, .15f, -.6f);
			Steel(1260, .026f);
		}

		void Impact()
		{
			// Leave the direct contact transient to the gameplay hit voice.
			Drum(Hit, 46, .295f);
			Layer(Hit+18, 505, 9, 153, 151, .385f, -.55f, 285, 2060, 65, true);
			Layer(Hit+27, 505, 9, 153, 151, .385f, .55f, 355, 2340, 53, true);
			Steel(Hit+17, .057f);
			Pluck(Hit+28, 146.83f, .09f, -.12f);
			Pluck(Hit+62, 440, .062f, .61f);
			Pluck(Hit+99, 587.33f, .043f, -.65f);
		}

		// Unequal wall reflections with a damped, cross-fed return.
		float WallL[2081] = {}, WallR[3163] = {};
		float ReturnL = 0, ReturnR = 0;

		static float Limit(float X)
		{
			// Symmetric soft ceiling below 0.48 leaves room for the dry strike.
			return X / FMath::Sqrt(1.f + 4.5f * X * X);
		}

	public:
		FCourtScoreGenerator(bool bFinisher, bool bPolearm)
			: Duration((bFinisher ? 1460 : 3300) * SamplesPerMs)
			, Hit(bFinisher ? 890 : 2680), bLance(bPolearm)
		{
			if (bFinisher) { LastWord(); }
			else { Zenith(); }
		}

		int32 NumSamples() const { return Duration * 2; }
		virtual int32 GetNumChannels() const override { return 2; }
		virtual bool IsFinished() const override { return Cursor >= Duration; }

		virtual int32 OnGenerateAudio(float* Out, int32 Size) override
		{
			const int32 Count = FMath::Min(Size / 2, Duration - Cursor);
			FMemory::Memzero(Out, Size * sizeof(float));
			for (FScoreLayer& L : Layers) { L.Mix(Out, Cursor, Count); }
			for (int32 I = 0; I < Count; ++I, ++Cursor)
			{
				float& Left = Out[2*I];
				float& Right = Out[2*I+1];
				float& A = WallL[Cursor % UE_ARRAY_COUNT(WallL)];
				float& B = WallR[Cursor % UE_ARRAY_COUNT(WallR)];
				ReturnL += .49f * (A - ReturnL);
				ReturnR += .49f * (B - ReturnR);
				A = Left + .37f * (ReturnL + ReturnR);
				B = Right + .37f * (ReturnL - ReturnR);
				float Gain = FMath::Min(1.f, (Duration - Cursor - 1) / (105.f * SamplesPerMs));
				const int32 UntilHit = Hit * SamplesPerMs - Cursor;
				if (UntilHit > 0)
				{
					Gain *= FMath::Clamp((UntilHit - 70 * SamplesPerMs) / (58.f * SamplesPerMs), 0.f, 1.f);
				}
				else
				{
					Gain *= FMath::Min(1.f, -UntilHit / (3.f * SamplesPerMs));
				}
				Left = Limit(Left + .24f * ReturnR) * Gain;
				Right = Limit(Right + .24f * ReturnL) * Gain;
			}
			return Count * 2;
		}
	};

#if !UE_BUILD_SHIPPING
	static bool ScoreReel(const ADreamCourtFighter& Fighter, FString& Root)
	{
		return Fighter.Court && Fighter.Court->bProbe &&
			FParse::Param(FCommandLine::Get(), TEXT("DreamCourtReel")) &&
			FParse::Value(FCommandLine::Get(), TEXT("DreamCourtShots="), Root) && !Root.IsEmpty();
	}
#endif

	UAudioComponent* PlayScore(ADreamCourtFighter& Fighter, bool bFinisher)
	{
		auto* Score = NewObject<UDreamCourtScore>(&Fighter, NAME_None, RF_Transient);
		Score->bFinisher = bFinisher;
		Score->bLance = Fighter.bLance;
		Score->NumChannels = 2;
		Score->SetSampleRate(ScoreRate);
		Score->Duration = bFinisher ? 1.46f : 3.3f;
		Score->bLooping = false;
#if !UE_BUILD_SHIPPING
		FString Root;
		if (ScoreReel(Fighter, Root))
		{
			const FString File = Root / FString::Printf(TEXT("Score%04d.f32"), Fighter.Court->Frame);
			FCourtScoreGenerator Render(bFinisher, Fighter.bLance);
			TArray<float> Samples;
			Samples.SetNumUninitialized(Render.NumSamples());
			Render.OnGenerateAudio(Samples.GetData(), Samples.Num());
			if (!FPaths::FileExists(File) && !FFileHelper::SaveArrayToFile(
				TArrayView<const uint8>(reinterpret_cast<const uint8*>(Samples.GetData()), Samples.Num() * sizeof(float)),
				*File, &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
			{
				UE_LOG(LogTemp, Error, TEXT("DSKCOURT cannot save %s"), *File);
			}
		}
#endif
		return UGameplayStatics::SpawnSound2D(&Fighter, Score);
	}

	void StopScore(UAudioComponent* Voice)
	{
		if (IsValid(Voice)) { Voice->FadeOut(StopFadeMs * .001f, 0.f); }
	}

	void StopScore(UAudioComponent* Voice, const ADreamCourtFighter& Fighter)
	{
		StopScore(Voice);
#if !UE_BUILD_SHIPPING
		FString Root;
		if (ScoreReel(Fighter, Root))
		{
			const FString File = Root / FString::Printf(TEXT("ScoreStop%04d.txt"), Fighter.Court->Frame);
			if (!FPaths::FileExists(File) && !FFileHelper::SaveStringToFile(FString::FromInt(StopFadeMs),
				*File, FFileHelper::EEncodingOptions::AutoDetect, &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
			{
				UE_LOG(LogTemp, Error, TEXT("DSKCOURT cannot save %s"), *File);
			}
		}
#endif
	}
}

ISoundGeneratorPtr UDreamCourtScore::CreateSoundGenerator(const FSoundGeneratorInitParams&)
{
	return MakeShared<UE::GlassCourt::FCourtScoreGenerator, ESPMode::ThreadSafe>(bFinisher, bLance);
}
