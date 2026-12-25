// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "DreamSkillBackend.h"
#include "DreamSkillNetHistory.h"
#include "DreamSkillNetClock.h"
#include "DreamSkillControls.h"
#include "DreamSkillNetComponent.generated.h"

class UDreamSkillComponent;
class UDreamSkillRouter;
class UPlayer;
class UStateTree;

/** Fixed-size client payload. Binding indexes the server's sorted list of physical inputs.
 * Neither arbitrary names nor actor references are deserialized from the client. */
USTRUCT()
struct DREAMSKILLRUNTIME_API FDreamSkillNetInput
{
	GENERATED_BODY()

	UPROPERTY() FGuid Session;
	UPROPERTY() FGuid Contract;
	UPROPERTY() FGuid Execution;
	UPROPERTY() uint32 Generation = 0;
	UPROPERTY() uint32 Revision = 0;
	UPROPERTY() uint32 Sequence = 0;
	/** Zero on press, original press sequence on release. */
	UPROPERTY() uint32 ReleaseOf = 0;
	UPROPERTY() uint8 Binding = 0;
	UPROPERTY() int64 SampleMs = 0;
};

/** Latest authoritative pose cursor for owners and simulated proxies. No one-shot effects. */
USTRUCT()
struct DREAMSKILLRUNTIME_API FDreamSkillNetState
{
	GENERATED_BODY()

	/** Monotonic on this replicated actor, including shutdown tombstones. */
	UPROPERTY() uint64 Epoch = 0;

	UPROPERTY() FGuid Session;
	UPROPERTY() FGuid Contract;
	UPROPERTY() FGuid Execution;
	UPROPERTY() uint32 Generation = 0;
	UPROPERTY() uint32 Revision = 0;
	UPROPERTY() int32 Version = 0;
	UPROPERTY() FName Slot;
	UPROPERTY() FName Action;
	UPROPERTY() FName State;
	UPROPERTY() int32 LocalMs = 0;
	UPROPERTY() int64 ServerMs = 0;
};

/** Cosmetic cursor only. It deliberately contains no actionable token, ability, target or grant. */
struct DREAMSKILLRUNTIME_API FDreamSkillNetCursor
{
	FName State, Slot, Action;
	int32 LocalMs = 0;
	FGuid Prediction;
	int32 Unresolved = 0, Replayed = 0;
};

/** Attach as a replicated subobject of the player-owned actor. This component drives its router.
 * Predictions are revocable presentation only. The authoritative router owns all GAS decisions. */
UCLASS(ClassGroup=(DreamSkill), meta=(BlueprintSpawnableComponent))
class DREAMSKILLRUNTIME_API UDreamSkillNetComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UDreamSkillNetComponent();
	/** After Equip and possession, pass an idle router. Call Shutdown before changing owners or sets.
	 * An interrupted host stays in recovery. Only server gameplay may authorize respawn or recovery
	 * and call Host->Recover() before retrying. A new connection cannot clear this state. */
	bool StartAuthority(UDreamSkillComponent* Host, UDreamSkillRouter* Router, UDreamSkillSet* Set, UStateTree* Tree, FString& Error);
	/** May be called before initial replication. Rebinding retires old local predictions. */
	bool BindClient(UDreamSkillSet* Set);
	void Shutdown();
	bool bAutoStep = true;
	/** Opt-in total age cap including dispatch delay (150 ms maximum). At RPC ingress the
	 * measured one-way lag plus one sampling margin also bounds transit. Current action only. */
	UPROPERTY(EditAnywhere, Category="DreamSkill|Network", meta=(ClampMin=0, ClampMax=150))
	int32 InputGraceMs = 0;
	int32 CompensatedSamples() const { return RecoveredSamples; }
	/** Received inputs still awaiting a definitive route decision on this authority. */
	int32 NumAuthorityInputs() const { return Queue.Num(); }
	TFunction<FDreamSkillContext()> MakeContext;
	bool StepAuthority(int64 NowMs, const FDreamSkillContext& Context = {});

	/** Optional startup/idle gate. Poll until ready before enabling controls. Only clock probes
	 * retry. No physical input or prediction is queued by this call. */
	bool PrepareInputClock();
	/** Owner client or local listen player. Invalid GUID means no prediction was started. */
	FGuid PredictInput(FName Input, bool bReleased = false);
	FName LastRejection() const { return Rejection; }
	const FDreamSkillNetState& Snapshot() const { return Visible; }
	/** Draw reversible local feedback. Rebuilt on demand from the latest authoritative cursor
	 * and still-unresolved physical input, never executing gameplay. Guarded transitions wait
	 * for authority. Use OnResolution for disposal, including on rejection or session change. */
	FDreamSkillNetCursor PresentationCursor() const;

	DECLARE_MULTICAST_DELEGATE_ThreeParams(FPrediction, FGuid, FName, bool);
	/** A None reason confirms. Always release only the resources keyed by this prediction ID. */
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FResolution, FGuid, FName, const FDreamSkillNetState&);
	DECLARE_MULTICAST_DELEGATE_OneParam(FSnapshot, const FDreamSkillNetState&);
	FPrediction OnPrediction;
	FResolution OnResolution;
	FSnapshot OnSnapshot;

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
protected:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	UFUNCTION(Server, Unreliable)
	void ServerClockSample(FGuid Session, uint32 Serial);
	UFUNCTION(Client, Unreliable)
	void ClientClockSample(FGuid Session, uint32 Serial, int64 ServerMs);
	UFUNCTION(Server, Reliable)
	void ServerInput(FDreamSkillNetInput Input);
	UFUNCTION(Client, Reliable)
	void ClientResult(uint32 Sequence, FName Reason, FDreamSkillNetState Result);
	UPROPERTY(ReplicatedUsing=OnRep_State)
	FDreamSkillNetState ReplicatedState;
	UFUNCTION()
	void OnRep_State();

	struct FLocal
	{
		FGuid Id;
		int64 At = 0;
		uint32 Revision = 0;
		uint32 ReleaseOf = 0;
		uint8 Binding = 0;
	};
	struct FQueued
	{
		FDreamSkillNetInput Input;
		uint64 CommandId = 0;
		// Server-only ingress facts. Never serialized or supplied by the owner.
		int64 ArrivalMs = 0;
		int32 NetworkBudgetMs = 0;
		int32 TotalLimitMs = 0;
	};
	struct FBudget
	{
		double Tokens = 16.;
		int64 Last = 0;
		bool Take(int64 Now);
	};

	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillRouter> Routes;
	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillSet> Profile;
	FDreamSkillControls InputControls;
	FDreamSkillNetHistory ServerHistory;
	int32 RecoveredSamples = 0;
	int32 ProfileVersion = 0;
	FString ProfileFingerprint;
	bool ProfileCurrent() const;
	uint64 Epoch = 0;
	int32 ServerBudgetMs() const;
	TWeakObjectPtr<UPlayer> Player;
	TArray<FName> Bindings;
	FGuid LocalContract;
	FDreamSkillNetState Visible;
	int64 SnapshotReceivedMs = 0;
	FDreamSkillNetClock InputClock;
	double NextClockReply = 0.;
	FName Rejection;
	uint32 Sent = 0, Received = 0;
	struct FPressReceipt
	{
		FDreamSkillNetInput Press;
		uint32 EnteredRevision = 0;
	};
	TMap<uint8, FPressReceipt> AcceptedPresses;
	TMap<uint8, uint32> LocalHeld, ServerHeld;
	TMap<uint32, FLocal> Pending;
	TArray<FQueued> Queue;
	FBudget Outbound, Inbound;
	double FractionMs = 0.;
	bool bStepping = false, bClosing = false;

	bool SamePlayer() const;
	int64 ServerTime() const;
	void Retire(FName Reason);
	void Resolve(uint32 Sequence, FName Reason);
	void Publish();
	void Accept(const FDreamSkillNetState& State);
	void Reply(uint32 Sequence, FName Reason);
	FName ValidateInput(const FDreamSkillNetInput& Input, int64 ArrivalMs, int64 Clock) const;
};
