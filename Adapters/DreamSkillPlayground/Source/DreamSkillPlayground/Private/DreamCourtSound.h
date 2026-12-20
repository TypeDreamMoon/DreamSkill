// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Sound/SoundWaveProcedural.h"
#include "DreamCourtSound.generated.h"

UCLASS(Transient)
class UDreamCourtSound final : public USoundWaveProcedural
{
	GENERATED_BODY()
public:
	static void Strike(UObject* World, float Force, bool Deflect);
	float PitchHz = 110;
	bool bBell = false;
	virtual ISoundGeneratorPtr CreateSoundGenerator(const FSoundGeneratorInitParams& Params) override;
};
