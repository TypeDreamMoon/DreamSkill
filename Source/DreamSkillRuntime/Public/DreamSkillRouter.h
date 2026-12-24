// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillBackend.h"
#include "DreamSkillInput.h"
#include "Components/ActorComponent.h"
#include "DreamSkillRouter.generated.h"

class UDreamSkillComponent;
class UDreamSkillTreeBridge;
class UStateTree;

struct DREAMSKILLRUNTIME_API FDreamSkillRouteTrace
{
	FName From, To, Edge, Trigger, Window, Reason, Leaf;
	FGuid RouteId, RequestId;
	FString SourceFile, Guard;
	int32 SourceLine = 0, Candidates = 0;
	int64 Now = 0, InputAt = -1;
	uint64 CommandId = 0;
	EDreamSkillResult Result = EDreamSkillResult::RejectedStopped;
	EDreamSkillPriority Priority = EDreamSkillPriority::Normal;
	bool bConsumed = false, bOverride = false, bFallback = false;
};

/** One authoritative input clock and one native StateTree per equipped actor.
 * Queue inputs first, then Step at an absolute millisecond timestamp. One winner per round. */
UCLASS(ClassGroup=(DreamSkill), meta=(BlueprintSpawnableComponent))
class DREAMSKILLRUNTIME_API UDreamSkillRouter : public UActorComponent
{
	GENERATED_BODY()

public:
	bool Start(UDreamSkillComponent* Host, UDreamSkillSet* Set, UStateTree* Tree, FString& Error);
	void Shutdown();
	uint64 Push(FName Trigger, int64 At);
	bool Grant(const FDreamSkillActionHandle& Expected, FName Name);
	bool Step(int64 Now, const FDreamSkillContext& Context = {});

	FName State() const { return Logical; }
	FName Observed() const;
	FName Leaf() const;
	/** All accepted commands, including explicit host signals. Automatic completion has no command. */
	int32 Consumed() const { return ConsumptionCount; }
	/** Only physical input edges, for comparison with the original skill replay. */
	int32 ConsumedInputs() const { return InputCount; }
	const TArray<FDreamSkillRouteTrace>& Trace() const { return History; }
	const FString& LastError() const { return Failure; }
#if WITH_EDITOR
	/** Read-only taps for a selected PIE component. Never modify the router in a callback. */
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FDebugInput, FName, int64, uint64);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FDebugStep, int64, const FDreamSkillContext&);
	DECLARE_MULTICAST_DELEGATE_OneParam(FDebugRoute, const FDreamSkillRouteTrace&);
	DECLARE_MULTICAST_DELEGATE_OneParam(FDebugFilter, const FString&);
	FDebugInput OnDebugInput;
	FDebugStep OnDebugStep;
	FDebugRoute OnDebugRoute;
	FDebugFilter OnDebugFilter;
	const TArray<FDreamSkillCommand>& DebugBuffer() const { return Input.Commands(); }
#endif

protected:
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	friend class UDreamSkillNetComponent;
	friend class UDreamSkillComponent;
	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillComponent> Skills;
	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillTreeBridge> Bridge;

	TArray<FDreamSkillRoute> Routes;
	TMap<FName, FName> InputMap;
	FDreamSkillInput Input;
	FName Logical;
	int64 Started = 0, NowMs = 0;
	int32 ConsumptionCount = 0, InputCount = 0;
	FDreamSkillActionHandle Active;
	TSet<FName> Grants;
	TArray<FDreamSkillRouteTrace> History;
	FString Failure;
	bool bInStep = false, bDeferredShutdown = false;
	FDelegateHandle Listener;
	TOptional<FDreamSkillRouteTrace> Waiting;
	TOptional<FDreamSkillReply> Resolved;
	int32 WaitingIndex = INDEX_NONE;

	void UpdateSource();
	void OnDecision(FGuid Id, FDreamSkillActionHandle Handle, FDreamSkillReply Reply);
	FDreamSkillReply Apply(FName Target, const FDreamSkillContext& Context);
	void FinishAttempt(int32 Index, FDreamSkillRouteTrace& Row, FDreamSkillReply Reply, const FDreamSkillContext& Context);
	void Record(FDreamSkillRouteTrace Row);
};
