// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "StateTreeConditionBase.h"
#include "StateTreeTaskBase.h"
#include "DreamSkillTreeNodes.generated.h"

/** The generator sets Edge for a request state or Action for an observation state. */
USTRUCT()
struct DREAMSKILLRUNTIME_API FDreamSkillTreeNodeData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Parameter")
	int32 Edge = INDEX_NONE;

	UPROPERTY(EditAnywhere, Category = "Parameter")
	FName Action;
};

USTRUCT()
struct DREAMSKILLRUNTIME_API FDreamSkillChosenCondition : public FStateTreeConditionCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FDreamSkillTreeNodeData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};

USTRUCT()
struct DREAMSKILLRUNTIME_API FDreamSkillObservingCondition : public FStateTreeConditionCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FDreamSkillTreeNodeData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};

USTRUCT()
struct DREAMSKILLRUNTIME_API FDreamSkillRouteTask : public FStateTreeTaskCommonBase
{
	GENERATED_BODY()
	using FInstanceDataType = FDreamSkillTreeNodeData;

	FDreamSkillRouteTask()
	{
		bShouldCallTick = false;
		bShouldStateChangeOnReselect = true;
	}

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};
