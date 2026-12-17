// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillTreeNodes.h"

#include "DreamSkillTreeBridge.h"
#include "StateTreeExecutionContext.h"

bool FDreamSkillChosenCondition::TestCondition(FStateTreeExecutionContext& Context) const
{
	UObject* Owner = Context.GetOwner();
	const auto* Bridge = Cast<UDreamSkillTreeBridge>(Owner);
	const int32 Edge = Context.GetInstanceData(*this).Edge;
	return Bridge && Bridge->Callback && Edge >= 0 && Bridge->Winner == Edge;
}

bool FDreamSkillObservingCondition::TestCondition(FStateTreeExecutionContext& Context) const
{
	UObject* Owner = Context.GetOwner();
	const auto* Bridge = Cast<UDreamSkillTreeBridge>(Owner);
	return Bridge && Bridge->Winner == INDEX_NONE && Bridge->Desired == Context.GetInstanceData(*this).Action;
}

EStateTreeRunStatus FDreamSkillRouteTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	UObject* Owner = Context.GetOwner();
	auto* Bridge = Cast<UDreamSkillTreeBridge>(Owner);
	if (!Bridge) { return EStateTreeRunStatus::Failed; }

	const auto& Data = Context.GetInstanceData(*this);
	if (Data.Edge == INDEX_NONE)
	{
		if (Bridge->Winner != INDEX_NONE || Data.Action.IsNone() || Bridge->Desired != Data.Action)
		{
			return EStateTreeRunStatus::Failed;
		}
		Bridge->Observed = Data.Action;
		return EStateTreeRunStatus::Running;
	}
	if (!Data.Action.IsNone() || !Bridge->Callback || Data.Edge != Bridge->Winner) { return EStateTreeRunStatus::Failed; }

	// Consume the invitation before calling gameplay code. Completion reselects Root in
	// the same tick and can now only enter the observation for the actual host result.
	auto* Submit = Bridge->Callback;
	Bridge->Callback = nullptr;
	Bridge->Winner = INDEX_NONE;
	Bridge->Observed = NAME_None;
	Bridge->Desired = (*Submit)(Data.Edge);
	return Bridge->Desired.IsNone() ? EStateTreeRunStatus::Failed : EStateTreeRunStatus::Succeeded;
}
