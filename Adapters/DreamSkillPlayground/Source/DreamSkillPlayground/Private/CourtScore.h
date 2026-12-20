// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Sound/SoundWaveProcedural.h"
#include "CourtScore.generated.h"

class ADreamCourtFighter;
class UAudioComponent;

UCLASS(Transient)
class UDreamCourtScore final : public USoundWaveProcedural
{
	GENERATED_BODY()
public:
	bool bFinisher = false;
	bool bLance = false;
	virtual ISoundGeneratorPtr CreateSoundGenerator(const FSoundGeneratorInitParams& Params) override;
};

namespace UE::GlassCourt
{
	UAudioComponent* PlayScore(ADreamCourtFighter& Fighter, bool bFinisher);
	void StopScore(UAudioComponent* Voice);
	// A probe can run without an audio device. Log its cut even when Voice is null.
	void StopScore(UAudioComponent* Voice, const ADreamCourtFighter& Fighter);
}
