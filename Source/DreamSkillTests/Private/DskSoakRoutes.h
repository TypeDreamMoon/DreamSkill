// Copyright DreamMoon. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && DSK_WITH_TREE

#include "DreamSkillDefinition.h"
#include "Misc/AutomationTest.h"
#include "StateTree.h"
#include "UObject/StrongObjectPtr.h"

class UDreamSkillComponent;
class UDreamSkillRouter;
class UDskAsyncTestBackend;

namespace UE::DreamSkill::Tests::Soak
{
	struct FRevision
	{
		TStrongObjectPtr<UDreamSkillSet> Set;
		TStrongObjectPtr<UStateTree> Tree;
		bool Build(int32 Version, FString& Error);
	};

	struct FCounts
	{
		int32 Rounds = 0, Equips = 0, Branches = 0, Deaths = 0, Interruptions = 0, LateResults = 0;
		int32 Revisions = 0, MismatchedTrees = 0, StaleHandles = 0;
	};

	// Reuse the compiled assets, never a router, actor or live lease across worlds.
	struct FRoutes
	{
		FRevision Before, After;
		int32 Divergence = INDEX_NONE;
		bool Prepare(FString& Error);
		bool Play(UDreamSkillComponent& Host, UDreamSkillRouter& Router, UDskAsyncTestBackend& Backend,
			FCounts& Counts, FString& Error) const;
	};
}

#endif
