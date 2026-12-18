// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "DskPairWireProbe.generated.h"

class FDreamSkillLeaseTable;
class UDreamSkillComponent;
class UDreamSkillPairParticipant;

/** The client may leave its own connection. No test RPC or gameplay input is exposed. */
UCLASS(Transient, NotBlueprintable)
class ADskPairWirePawn final : public ACharacter
{
	GENERATED_BODY()

public:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	double JoinedAt = 0.;
};

/** Only selected by an explicit map URL in a standalone dedicated server process. */
UCLASS(Transient, NotBlueprintable)
class ADskPairWireMode final : public AGameModeBase
{
	GENERATED_BODY()

public:
	explicit ADskPairWireMode(const FObjectInitializer& Init);
	virtual void BeginPlay() override;
	virtual void PostLogin(APlayerController* NewPlayer) override;
	virtual void Logout(AController* Exiting) override;
	virtual void Tick(float DeltaSeconds) override;

private:
	bool Arm(APlayerController* Player);
	void FailProbe(const TCHAR* Reason);

	UPROPERTY(Transient)
	TObjectPtr<APlayerController> Peer;

	TWeakObjectPtr<UDreamSkillComponent> Host;
	TWeakObjectPtr<UDreamSkillPairParticipant> Hero;
	TWeakObjectPtr<ADskPairWirePawn> Receiver;
	TSharedPtr<FDreamSkillLeaseTable> Leases;
	double Deadline = 0., LoggedOutAt = 0.;
	int32 HeldAtMs = 0, Locks = 0, Restores = 0, DamageEvents = 0;
	bool bArmed = false, bAfterCommit = false, bCheckedLoss = false;
};
