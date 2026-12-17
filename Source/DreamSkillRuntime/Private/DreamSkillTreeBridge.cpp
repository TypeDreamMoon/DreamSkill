// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillTreeBridge.h"

#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"
#include "StateTree.h"
#include "StateTreeExecutionContext.h"
#include "StructUtils/PropertyBag.h"

namespace UE::DreamSkill::Routing
{
	static bool BindActor(FStateTreeExecutionContext& Context, AActor* Actor)
	{
		return IsValid(Actor) && Context.IsValid() && Context.SetContextDataByName(TEXT("Actor"), FStateTreeDataView(Actor))
			&& Context.AreContextDataViewsValid();
	}
}

UWorld* UDreamSkillTreeBridge::GetWorld() const
{
	return Host.IsValid() ? Host->GetWorld() : nullptr;
}

bool UDreamSkillTreeBridge::MatchesFingerprint(const UStateTree* Tree, const FString& ExpectedFingerprint)
{
	if (!IsValid(Tree) || ExpectedFingerprint.IsEmpty() || !Tree->IsReadyToRun()) { return false; }
	const auto Value = Tree->GetDefaultParameters().GetValueString(TEXT("DreamSkillFingerprint"));
	return Value.HasValue() && Value.GetValue().Equals(ExpectedFingerprint, ESearchCase::CaseSensitive);
}

bool UDreamSkillTreeBridge::Observe(FStateTreeExecutionContext& Context, FString& Error)
{
	if (bStopRequested)
	{
		Error = TEXT("Routing was stopped during the current step.");
		return false;
	}
	const TArray<FName> Names = Context.GetActiveStateNames();
	Leaf = Names.IsEmpty() ? NAME_None : Names.Last();
	if (Context.GetStateTreeRunStatus() != EStateTreeRunStatus::Running || Winner != INDEX_NONE || Callback
		|| Observed.IsNone() || Observed != Desired || !Leaf.ToString().StartsWith(TEXT("Observe_")))
	{
		Error = FString::Printf(TEXT("Routing tree did not settle on '%s' (leaf '%s', observed '%s')."),
			*Desired.ToString(), *Leaf.ToString(), *Observed.ToString());
		return false;
	}
	return true;
}

bool UDreamSkillTreeBridge::Start(UStateTree* Tree, AActor* Actor, const FString& ExpectedFingerprint,
	FName InitialState, FString& Error)
{
	Error.Reset();
	if (bExecuting || !IsValid(Actor) || InitialState.IsNone())
	{
		Error = TEXT("A routing tree needs a valid actor, an initial state and an idle bridge.");
		return false;
	}
	if (!MatchesFingerprint(Tree, ExpectedFingerprint))
	{
		Error = TEXT("The routing tree is not ready or does not match the skill set fingerprint.");
		return false;
	}
	Stop();
	Asset = Tree;
	Host = Actor;
	Fingerprint = ExpectedFingerprint;
	Desired = InitialState;
	bExecuting = true;
	ON_SCOPE_EXIT
	{
		bExecuting = false;
		if (bStopRequested || !Error.IsEmpty()) { Stop(); }
	};

	FStateTreeExecutionContext Context(*this, *Tree, Storage);
	if (!UE::DreamSkill::Routing::BindActor(Context, Actor) || Context.Start() != EStateTreeRunStatus::Running)
	{
		Error = TEXT("Could not start the routing tree with the supplied actor and initial state.");
		return false;
	}
	return Observe(Context, Error);
}

bool UDreamSkillTreeBridge::Step(int32 EdgeIndex, FName CurrentState, TFunctionRef<FName(int32)> Submit, FString& Error)
{
	Error.Reset();
	if (bExecuting || EdgeIndex < INDEX_NONE || CurrentState.IsNone())
	{
		Error = TEXT("Invalid or reentrant routing step.");
		return false;
	}
	if (!Host.IsValid() || !MatchesFingerprint(Asset.Get(), Fingerprint))
	{
		Error = TEXT("The routing tree, host actor or skill set fingerprint is no longer valid.");
		Stop();
		return false;
	}

	bExecuting = true;
	ON_SCOPE_EXIT
	{
		Callback = nullptr;
		Winner = INDEX_NONE;
		bExecuting = false;
		if (bStopRequested || !Error.IsEmpty()) { Stop(); }
	};

	FStateTreeExecutionContext Context(*this, *Asset, Storage);
	if (!UE::DreamSkill::Routing::BindActor(Context, Host.Get()))
	{
		Error = TEXT("Could not restore the routing tree context.");
		return false;
	}

	// The host owns time. A zero-delta tick only advances the route selection.
	Desired = CurrentState;
	if (EdgeIndex == INDEX_NONE || Observed != CurrentState)
	{
		Context.Tick(0.f);
		if (!Observe(Context, Error)) { return false; }
	}
	if (EdgeIndex != INDEX_NONE)
	{
		Winner = EdgeIndex;
		Callback = &Submit;
		Context.Tick(0.f);
		return Observe(Context, Error);
	}
	return true;
}

void UDreamSkillTreeBridge::Stop()
{
	if (bExecuting)
	{
		bStopRequested = true;
		return;
	}
	bExecuting = true;
	if (Host.IsValid() && MatchesFingerprint(Asset.Get(), Fingerprint))
	{
		FStateTreeExecutionContext Context(*this, *Asset, Storage);
		if (UE::DreamSkill::Routing::BindActor(Context, Host.Get()) && Context.GetStateTreeRunStatus() == EStateTreeRunStatus::Running)
		{
			Context.Stop();
		}
	}
	Storage.Reset();
	Asset = nullptr;
	Host.Reset();
	Fingerprint.Reset();
	Observed = Desired = Leaf = NAME_None;
	bStopRequested = false;
	bExecuting = false;
}
