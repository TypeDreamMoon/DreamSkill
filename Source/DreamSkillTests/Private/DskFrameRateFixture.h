// Copyright DreamMoon. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && DSK_WITH_TREE

#include "CoreMinimal.h"

class FAutomationTestBase;
class UDreamSkillSet;
class UStateTree;

namespace UE::DreamSkill::Tests::Rate
{
	struct FResult
	{
		FString Name;
		int32 MaxStepMs = 0, Ticks = 0, Samples = 0, Closing = 0, Markers = 0, Paid = 0, Hits = 0;
		int32 FireMs = 0, ContactMs = 0, Cleanup = 0, ComboMs = 0, Branches = 0;
		double SweepMs = 0, FlightErrorCm = 0;
	};
	bool RunCombat(FAutomationTestBase& Test, TConstArrayView<int32> Times, FResult& Result);
	bool RunRoutes(FAutomationTestBase& Test, UDreamSkillSet& Set, UStateTree& Tree, int32 Full,
		TConstArrayView<int32> Times, FResult& Result);
}
#endif
