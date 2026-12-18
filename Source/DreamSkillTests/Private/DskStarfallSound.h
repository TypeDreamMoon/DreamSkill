// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Sound/SoundWaveProcedural.h"
#include "DskStarfallSound.generated.h"

class UDreamSkillPresentationComponent;

/** Each play creates its own seekable oscillator, even when two viewers share the same wave. */
UCLASS(Transient, NotBlueprintable)
class UDskStarfallSound final : public USoundWaveProcedural
{
	GENERATED_BODY()

public:
	enum class EPart : uint8 { Theme, Charge, Impact };
	EPart Part = EPart::Theme;
	virtual bool IsSeekable() const override { return true; }
	virtual ISoundGeneratorPtr CreateSoundGenerator(const FSoundGeneratorInitParams& Params) override;
};

namespace UE::DreamSkill::Tests::Starfall
{
	void BindSound(UDreamSkillPresentationComponent& Show);
}
