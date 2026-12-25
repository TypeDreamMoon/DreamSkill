// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "GameFramework/GameModeBase.h"
#include "DskTravelMode.generated.h"

class FDreamSkillLeaseTable;
class UDreamSkillComponent;
class UDskAsyncTestBackend;

/** Standalone non-seamless travel probe. No automatic startup, map actors or project settings. */
UCLASS(Transient, NotBlueprintable)
class ADskTravelMode final : public AGameModeBase
{
	GENERATED_BODY()

public:
	explicit ADskTravelMode(const FObjectInitializer& Initializer);
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	bool EquipProbe();
	bool ReleaseProbe();
	void FailProbe(FString Why);

	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillComponent> Host;
	UPROPERTY(Transient)
	TObjectPtr<UDskAsyncTestBackend> Backend;
	TSharedPtr<FDreamSkillLeaseTable> Table;
	FGuid AssetLease;
	uint64 VisitsAtStart = 0;
	bool bReady = false;
	bool bPending = false;
	bool bLeaving = false;
};
