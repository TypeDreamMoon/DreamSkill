// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "GameFramework/GameModeBase.h"
#include "DskSpaceRenderProbe.generated.h"

struct FDskRealmProbe;

/** Standalone, explicit-entry render test only. No module startup or global hooks. */
UCLASS(Transient, NotBlueprintable)
class ADskSpaceRenderMode final : public AGameModeBase
{
	GENERATED_BODY()

public:
	explicit ADskSpaceRenderMode(const FObjectInitializer& Init);
	virtual void BeginPlay() override;
	virtual void Tick(float Seconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
	TSharedPtr<FDskRealmProbe> Probe;
};
