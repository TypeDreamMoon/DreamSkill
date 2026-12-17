// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "StateTreeInstanceData.h"
#include "DreamSkillTreeBridge.generated.h"

class AActor;
class UStateTree;
struct FStateTreeExecutionContext;

/** One running generated routing tree per owner. Arbitration and resource commitment stay with the host. */
UCLASS(Transient)
class DREAMSKILLRUNTIME_API UDreamSkillTreeBridge final : public UObject
{
	GENERATED_BODY()

public:
	static bool MatchesFingerprint(const UStateTree* Tree, const FString& ExpectedFingerprint);
	bool Start(UStateTree* Tree, AActor* Actor, const FString& ExpectedFingerprint, FName InitialState, FString& Error);

	/** Synchronize any external state change before dispatch. INDEX_NONE requests observation only.
	 * Submit returns the actual state after the attempt, including when the action was rejected.
	 * A false result reports a tree error. A callback that already ran must never be replayed. */
	bool Step(int32 EdgeIndex, FName CurrentState, TFunctionRef<FName(int32)> Submit, FString& Error);
	void Stop();

	/** Physical state name from the execution context and logical state from the observation task. */
	FName GetLeaf() const { return Leaf; }
	FName GetObservedState() const { return Observed; }
	virtual UWorld* GetWorld() const override;

private:
	friend struct FDreamSkillChosenCondition;
	friend struct FDreamSkillObservingCondition;
	friend struct FDreamSkillRouteTask;

	UPROPERTY(Transient)
	TObjectPtr<UStateTree> Asset;

	UPROPERTY(Transient)
	FStateTreeInstanceData Storage;

	TWeakObjectPtr<AActor> Host;
	FString Fingerprint;
	FName Desired;
	FName Observed;
	FName Leaf;
	int32 Winner = INDEX_NONE;
	TFunctionRef<FName(int32)>* Callback = nullptr;
	bool bExecuting = false;
	bool bStopRequested = false;

	bool Observe(FStateTreeExecutionContext& Context, FString& Error);
};
