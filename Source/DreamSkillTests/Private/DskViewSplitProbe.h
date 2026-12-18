// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "DskViewSplitProbe.generated.h"

struct FDskSplitProbe;

/** Each player owns a real game HUD. DrawCount distinguishes actual paints from visibility flags. */
UCLASS(Transient, NotBlueprintable)
class ADskViewSplitHUD final : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;
	int32 DrawCount = 0;
};

/** Explicit standalone Entry-map harness. Never auto-registers a world or viewport delegate. */
UCLASS(Transient, NotBlueprintable)
class ADskViewSplitMode final : public AGameModeBase
{
	GENERATED_BODY()

public:
	explicit ADskViewSplitMode(const FObjectInitializer& Init);
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	TSharedPtr<FDskSplitProbe> Probe;
};
