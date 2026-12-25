// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskSoakRoutes.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && DSK_WITH_TREE
namespace UE::DreamSkill::Tests::Soak
{
	struct FWatch
	{
		TWeakObjectPtr<UObject> Object;
		FName Type;
	};

	struct FWorldRun
	{
		FRoutes Routes;
		FCounts Counts;
		int32 Worlds = 0, Ticks = 0, Timeouts = 0, NormalFinishes = 0, EndPlayAborts = 0;
		int32 RoleAcquires = 0, ResourceAcquires = 0, ResourceReleases = 0;
		int32 Collected = 0, Survivors = 0, Collections = 0, ResidualRoles = 0;
		int32 ResidualHandles = 0, ResidualResources = 0, ResidualScheduled = 0;
		uint64 Dispatches = 0, Visits = 0, Samples = 0;
		double SimSeconds = 0.;
		TArray<FWatch> Retired;

		bool Batch(int32 Limit, double BudgetSeconds, FString& Error, bool bForceMidWorldGc = false);
		bool CheckCollection(FString& Error);
	};
}
#endif
