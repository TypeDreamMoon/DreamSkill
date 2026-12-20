// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

/** A real authority world for host and routing tests using the asynchronous test backend. */
struct FDskTestWorld
{
	bool Open(FAutomationTestBase& Test)
	{
		if (!Test.TestTrue(TEXT("Create test world"), World.CreateTestWorld(EWorldType::Game))) { return false; }
		Fighter = World.GetTestWorld()->SpawnActor<AActor>();
		return Test.TestNotNull(TEXT("Spawn skill owner"), Fighter);
	}

	bool BeginPlay() { return World.BeginPlayInTestWorld(); }
	bool Tick(float Seconds) { return World.TickTestWorld(Seconds); }

	FTestWorldWrapper World;
	AActor* Fighter = nullptr;
};
