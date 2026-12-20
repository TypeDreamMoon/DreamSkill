// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "DskSandboxWireProbe.generated.h"

namespace UE::DreamSkill::Tests::SandboxWire { struct FPlayback; }

USTRUCT()
struct FDskSandboxWireInput
{
	GENERATED_BODY()

	UPROPERTY()
	int32 AtMs = 0;
	UPROPERTY()
	uint8 Command = 0;
};

/** Only the host world carries RPCs. A client can acknowledge a checkpoint, never submit combat results. */
UCLASS(Transient, NotBlueprintable)
class ADskSandboxWireController final : public APlayerController
{
	GENERATED_BODY()
public:
	UFUNCTION(Client, Reliable)
	void ClientCompareSandbox(FGuid RunId, int32 Peer, int32 ThroughMs, const TArray<FDskSandboxWireInput>& Inputs,
		int32 FirstEvent, const TArray<FString>& Events, const FString& Snapshot);
	UFUNCTION(Server, Reliable)
	void ServerVerifiedSandbox(FGuid RunId, int32 ThroughMs);
	UFUNCTION(Client, Reliable)
	void ClientFinishSandbox(FGuid RunId);

	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	bool IsWireClient() const;
	void Pump();
	FDelegateHandle FrameHandle;
	TSharedPtr<UE::DreamSkill::Tests::SandboxWire::FPlayback> Playback;
	TArray<FString> ExpectedEvents;
	FString ExpectedSnapshot;
	int32 VerifiedMs = 0;
};

/** Explicit /Engine/Maps/Entry test mode, gated by -DreamSkillSandboxWire -MULTIHOME=127.0.0.1. */
UCLASS(Transient, NotBlueprintable)
class ADskSandboxWireMode final : public AGameModeBase
{
	GENERATED_BODY()
public:
	explicit ADskSandboxWireMode(const FObjectInitializer& Init);
	virtual void BeginPlay() override;
	virtual void PostLogin(APlayerController* NewPlayer) override;
	virtual void Logout(AController* Exiting) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	void Verified(ADskSandboxWireController* Controller, FGuid RunId, int32 ThroughMs);

private:
	void Pump();
	FDelegateHandle FrameHandle;
	void SendCheckpoint(int32 Index);
	void FailProbe(const FString& Reason);
	TSharedPtr<UE::DreamSkill::Tests::SandboxWire::FPlayback> Playback;
	TArray<TWeakObjectPtr<ADskSandboxWireController>> Peers;
	int32 SentMs[2] = {}, VerifiedMs[2] = {};
	double Deadline = 0.;
	int32 Disconnected = 0;
	bool bSettled = false;
};
