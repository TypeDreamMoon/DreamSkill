// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillExecution.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "DskStarfallWireProbe.generated.h"

class UDreamSkillComponent;
class UDreamSkillPresentationComponent;
class UDreamSkillSet;
struct FDskStarfallWireRender;
namespace UE::DreamSkill::Tests::Starfall { struct FRun; }

/** Test-only, server-to-client playback instructions. There is no gameplay RPC or client acknowledgement. */
UCLASS(Transient, NotBlueprintable)
class ADskStarfallWireController final : public APlayerController
{
	GENERATED_BODY()
public:
	UFUNCTION(Client, Reliable)
	void ClientWarmStarfall(const FString& Fingerprint);
	UFUNCTION(Client, Reliable)
	void ClientStartStarfall(FGuid OwnerId, FGuid Execution, int32 Version, const FString& Fingerprint);
	UFUNCTION(Client, Reliable)
	void ClientSampleStarfall(FGuid Execution, int32 AtMs);

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	bool IsWireClient() const;
	void FailProbe(const TCHAR* Reason);
	bool PrepareObserver(const FString& Fingerprint, FString& Error);
	void ApplySample(int32 AtMs);

	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillSet> Publication;
	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillComponent> LocalHost;
	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillPresentationComponent> Show;
	TWeakObjectPtr<AActor> Original;
	TSharedPtr<FDskStarfallWireRender> Render;
	TArray<int32> PendingSamples;
	FDreamSkillActionHandle Handle;
	int32 Next = 0;
	bool bSkip = false, bSkipped = false, bContinued = false;
};

/** Select explicitly on /Engine/Maps/Entry with -DreamSkillStarfallWire -MULTIHOME=127.0.0.1. */
UCLASS(Transient, NotBlueprintable)
class ADskStarfallWireMode final : public AGameModeBase
{
	GENERATED_BODY()
public:
	explicit ADskStarfallWireMode(const FObjectInitializer& Init);
	virtual void BeginPlay() override;
	virtual void PostLogin(APlayerController* NewPlayer) override;
	virtual void Logout(AController* Exiting) override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	void FailProbe(const FString& Reason);
	TArray<TWeakObjectPtr<ADskStarfallWireController>> Peers;
	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillSet> Prepared;
	TSharedPtr<UE::DreamSkill::Tests::Starfall::FRun> Battle;
	FDreamSkillActionHandle Handle;
	double Deadline = 0., ReadyAt = 0., StartedAt = 0.;
	int32 Next = 0, Disconnected = 0;
	bool bSettled = false;
	FString Evidence;
};
