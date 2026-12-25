// Copyright DreamMoon. All Rights Reserved.

#include "Modules/ModuleManager.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "DskWorldBudget.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "UObject/GarbageCollection.h"

namespace UE::DreamSkill::Tests
{
	static int32 GNumRetiredDskTestWorlds = 0;
	static bool bCheckingDskTestBudget = false;

	void CheckTestWorldBudget()
	{
		if (!IsInGameThread() || !GNumRetiredDskTestWorlds || bCheckingDskTestBudget || IsGarbageCollecting() || IsEngineExitRequested()) { return; }
		const int64 Before = FPlatformAtomics::AtomicRead(&GRHIGlobals.ReservedResources.VirtualSize);
		// A destroyed UWorld can retain its scene until the next GC. Reserve headroom
		// for the next group of fixtures without raising the graphics driver's budget.
		// VirtualSize is published asynchronously. Also check the number of retired scenes
		// so an entire batch cannot be queued before the first reported reservation.
		const int32 Limit = Before >= (int64(96) << 30) ? 3 : 6;
		if (GNumRetiredDskTestWorlds < Limit) { return; }
		TGuardValue<bool> Guard(bCheckingDskTestBudget, true);
		const int32 Count = GNumRetiredDskTestWorlds;
		GNumRetiredDskTestWorlds = 0;
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		FlushRenderingCommands();
		const int64 After = FPlatformAtomics::AtomicRead(&GRHIGlobals.ReservedResources.VirtualSize);
		UE_LOG(LogTemp, Display, TEXT("DSKWORLD retired=%d virtualBefore=%lld virtualAfter=%lld"), Count, Before, After);
	}
}

class FDreamSkillTestsModule final : public IModuleInterface
{
	FDelegateHandle Cleanup, Completed;
	virtual void StartupModule() override
	{
		if (!GIsEditor || !FParse::Param(FCommandLine::Get(), TEXT("DreamSkillTestWorldGC"))) { return; }
		Cleanup = FWorldDelegates::OnPostWorldCleanup.AddLambda([](UWorld* World, bool, bool bCleanupResources)
		{
			if (bCleanupResources && World && World->WorldType == EWorldType::Game && GIsAutomationTesting &&
				FAutomationTestFramework::Get().GetCurrentTestFullPath().StartsWith(TEXT("DreamSkill")))
			{
				++UE::DreamSkill::Tests::GNumRetiredDskTestWorlds;
			}
		});
		Completed = FAutomationTestFramework::Get().OnTestEndEvent.AddLambda([](FAutomationTestBase* Test)
		{
			if (Test && Test->GetBeautifiedTestName().StartsWith(TEXT("DreamSkill"))) { UE::DreamSkill::Tests::CheckTestWorldBudget(); }
		});
	}

	virtual void ShutdownModule() override
	{
		if (Cleanup.IsValid()) { FWorldDelegates::OnPostWorldCleanup.Remove(Cleanup); }
		if (Completed.IsValid()) { FAutomationTestFramework::Get().OnTestEndEvent.Remove(Completed); }
	}
};

IMPLEMENT_MODULE(FDreamSkillTestsModule, DreamSkillTests)
#else
IMPLEMENT_MODULE(FDefaultModuleImpl, DreamSkillTests)
#endif
