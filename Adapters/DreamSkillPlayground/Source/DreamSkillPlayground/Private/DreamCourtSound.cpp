// Copyright DreamMoon. All Rights Reserved.

#include "DreamCourtSound.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundGenerator.h"

namespace UE::GlassCourt
{
	class FStrikeTone final : public ISoundGenerator
	{
		float Hz;
		bool Bell;
		int32 Frame = 0;
		FRandomStream Noise{843};
	public:
		FStrikeTone(float InHz, bool InBell) : Hz(InHz), Bell(InBell) {}
		virtual int32 GetNumChannels() const override { return 1; }
		virtual bool IsFinished() const override { return Frame>=19200; }
		virtual int32 OnGenerateAudio(float* Out, int32 Size) override
		{
			const int32 Count = FMath::Min(Size,19200-Frame);
			for (int32 I=0; I<Count; ++I, ++Frame)
			{
				const float T = Frame/48000.f;
				const float Attack = FMath::Min(T*900.f,1.f);
				const float Osc = Bell ? FMath::Sin(UE_TWO_PI*Hz*T)+.35f*FMath::Sin(UE_TWO_PI*Hz*T*2.63f)
					: FMath::Sin(UE_TWO_PI*(Hz*T+1.7f*(1-FMath::Exp(-85*T))));
				Out[I] = Attack*(.28f*Osc*FMath::Exp((Bell?-16:-25)*T)+.32f*Noise.FRandRange(-1,1)*FMath::Exp(-55*T));
			}
			FMemory::Memzero(Out+Count,(Size-Count)*sizeof(float));
			return Count;
		}
	};
}

ISoundGeneratorPtr UDreamCourtSound::CreateSoundGenerator(const FSoundGeneratorInitParams&)
{
	return MakeShared<UE::GlassCourt::FStrikeTone,ESPMode::ThreadSafe>(PitchHz,bBell);
}

void UDreamCourtSound::Strike(UObject* World, float Force, bool Deflect)
{
	auto* Sound = NewObject<UDreamCourtSound>(World,NAME_None,RF_Transient);
	Sound->NumChannels = 1;
	Sound->SetSampleRate(48000);
	Sound->Duration = .4f;
	Sound->bLooping = false;
	Sound->PitchHz = Deflect ? 1174.66f : FMath::Lerp(160.f,64.f,Force);
	Sound->bBell = Deflect;
	UGameplayStatics::PlaySound2D(World,Sound,.88f);
}
