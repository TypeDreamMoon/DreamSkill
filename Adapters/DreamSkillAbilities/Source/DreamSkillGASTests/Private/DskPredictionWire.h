// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskGasFixture.h"
#include "GameFramework/GameModeBase.h"
#include "DskPredictionWire.generated.h"

class UDreamSkillComponent;
class UDreamSkillNetComponent;
class UDreamSkillRouter;

/** Uncooked, explicit loopback-only transport fixture. No project assets or map setup. */
UCLASS(Transient, NotBlueprintable)
class ADskPredictionPeer final : public ADskGasFighter
{
	GENERATED_BODY()
public:
	ADskPredictionPeer();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	bool Complete() const { return bReported && Impacts == 1; }
	void Finish();
	bool Cleanup();
	FGuid Session() const;
	void ConfigureGrace(bool bEnabledForPeer);
	void ArmDisconnect() { bInterrupt = true; }
	bool Interrupt();
	bool Released() const;
	void FinishInterrupted();
	void SetPreviousSession(FGuid Previous) { PriorSession = Previous; }

private:
	UPROPERTY(Transient) TObjectPtr<UDreamSkillComponent> Host;
	UPROPERTY(Transient) TObjectPtr<UDreamSkillRouter> Router;
	UPROPERTY(Transient) TObjectPtr<UDreamSkillNetComponent> Link;
	UFUNCTION(Server, Reliable) void ServerRefill();
	UFUNCTION(Client, Reliable) void ClientRetry(FGuid Retired, bool bLeaveDuringCast, bool bSampleRelease);
	UFUNCTION(Client, Reliable) void ClientDisconnectNow();
	void SubmitTap(FGuid Retired);
	void TryGraceRelease();
	bool VerifyGraceRoute() const;
	bool ActiveGAS() const;
	UFUNCTION(Server, Reliable) void ServerReconciled(FGuid Rejected);
	UFUNCTION(Client, Reliable) void ClientFinish();

	bool bEnabled = false, bRefilled = false, bReported = false;
	double ReadyAt = 0.;
	FGuid Denied, Press, Release, PriorSession;
	TWeakObjectPtr<AActor> ContactTarget;
	int32 Replies = 0, Started = 0, Entered = 0, Impacts = 0, Ended = 0;
	bool bInterrupt = false, bArmed = false, bSubmitTap = false;
	bool bGrace = false, bCompensate = false, bClockReady = false;
	int32 BeforeMs = INDEX_NONE, AuthoredMs = INDEX_NONE;
	float PingMs = 0.f;
};

UCLASS(Transient, NotBlueprintable)
class ADskPredictionMode final : public AGameModeBase
{
	GENERATED_BODY()
public:
	ADskPredictionMode();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void PostLogin(APlayerController* NewPlayer) override;
	virtual void Logout(AController* Exiting) override;

private:
	TArray<TWeakObjectPtr<ADskPredictionPeer>> Peers;
	double Deadline = 0.;
	TArray<FGuid> Sessions;
	int32 Expected = 2, Closed = 0, Wave = 1, Waves = 1;
	bool bSettled = false;
	bool bDisconnect = false, bGrace = false;
	double ReleasedAt = 0.;
	uint32 QuietTicks = 0;
	void CheckInterruptedPair();
};
