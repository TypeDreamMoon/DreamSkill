// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillScheduler.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillComponent.h"
#include "DskHostTests.h"
#include "DskTestWorld.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Tests::Scheduling
{
	struct FParticipant
	{
		UDreamSkillComponent* Host = nullptr;
		UDskAsyncTestBackend* Backend = nullptr;

		bool Attach(AActor* Actor, FAutomationTestBase& Test, bool bCentral = true)
		{
			if (!Actor) { return false; }
			Host = NewObject<UDreamSkillComponent>(Actor);
			if (!Host->UseWorldScheduler(bCentral)) { return false; }
			Host->RegisterComponent();
			Backend = NewObject<UDskAsyncTestBackend>(Host);
			auto* Set = NewObject<UDreamSkillSet>();
			Set->SetId = TEXT("Schedule");
			Set->Backend = Backend->Kind();
			auto* Skill = NewObject<UDreamSkillAsset>(Set);
			auto& Def = Skill->Definition;
			Def.SkillId = TEXT("Pulse");
			Def.Ability = TEXT("GA_Pulse");
			Def.Entry = TEXT("Cast");
			for (FName Id : { FName(TEXT("Cast")), FName(TEXT("Release")) })
			{
				auto& Stage = Def.Actions.AddDefaulted_GetRef();
				Stage.Id = Id;
				Stage.DurationMs = Id == TEXT("Cast") ? 125 : 50;
				Stage.Markers.Add(TEXT("Start"), 0);
				Stage.Markers.Add(TEXT("Contact"), 32);
			}
			Set->Skills.Add(TEXT("Hand"), Skill);
			FString Error;
			if (Host->Equip(Set, Backend, Error)) { return true; }
			Test.AddError(Error);
			return false;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskWorldClockSleep, "DreamSkill.Runtime.Scheduler.SleepAndWake",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskWorldClockSleep::RunTest(const FString&)
	{
		FDskTestWorld Fixture;
		if (!Fixture.Open(*this)) { return false; }
		auto* World = Fixture.World.GetTestWorld();
		auto* Clock = World->GetSubsystem<UDreamSkillScheduler>();
		FParticipant Auto, Legacy;
		if (!TestNotNull(TEXT("Real authority world has a scheduler"), Clock) || !Auto.Attach(Fixture.Fighter, *this)
			|| !Legacy.Attach(World->SpawnActor<AActor>(), *this, false) || !Fixture.BeginPlay()) { return false; }
		constexpr float Step = 1.f / 32.f;
		Fixture.Tick(Step);
		TestTrue(TEXT("No work on idle hosts"), !Clock->IsDispatchEnabled() && Clock->NumScheduled() == 0
			&& Clock->NumDispatches() == 0 && !Auto.Host->IsComponentTickEnabled());

		TArray<int32> Marks;
		const auto Handle = Auto.Host->OnMarker.AddLambda([&](FDreamSkillActionHandle, FName, int32 At) { Marks.Add(At); });
		ON_SCOPE_EXIT { Auto.Host->OnMarker.Remove(Handle); };
		if (!Auto.Host->Request(TEXT("Hand")).Committed() || !Legacy.Host->Request(TEXT("Hand")).Committed()) { return false; }
		TestTrue(TEXT("One shared tick, no redundant per-host tick"), Clock->NumScheduled() == 1 && Clock->IsDispatchEnabled()
			&& Auto.Host->IsWorldScheduled() && Auto.Host->IsComponentTickEnabled() && !Auto.Host->PrimaryComponentTick.IsTickFunctionEnabled()
			&& Legacy.Host->PrimaryComponentTick.IsTickFunctionEnabled() && !Legacy.Host->IsWorldScheduled());
		TestFalse(TEXT("Cannot exchange drivers mid-cast"), Auto.Host->UseWorldScheduler(false));
		Fixture.Tick(Step);
		TestTrue(TEXT("Cheap phase advances without marker work"), Auto.Host->Snapshot().LocalMs == 31 &&
			Clock->NumSamples() == 1 && !Clock->NumDriverSamples() && Marks.Num() == 1 && Marks[0] == 0);
		auto* Pauser = World->SpawnActor<APlayerState>();
		if (!TestNotNull(TEXT("Pause fixture"), Pauser)) { return false; }
		World->GetWorldSettings()->SetPauserPlayerState(Pauser);
		Fixture.Tick(Step);
		World->GetWorldSettings()->SetPauserPlayerState(nullptr);
		TestTrue(TEXT("Neither clock consumes paused time"), Clock->NumDispatches() == 1
			&& Auto.Host->Snapshot().LocalMs == 31 && Legacy.Host->Snapshot().LocalMs == 31);
		for (auto* Host : { Auto.Host, Legacy.Host }) { Host->GetOwner()->CustomTimeDilation = .5f; }
		Fixture.Tick(Step);
		TestTrue(TEXT("Dilated boundary crossing matches legacy"), Auto.Host->Snapshot().LocalMs == 46
			&& Legacy.Host->Snapshot().LocalMs == 46 && Marks.Num() == 2 && Marks[1] == 32 && Clock->NumDriverSamples() == 1);
		for (auto* Host : { Auto.Host, Legacy.Host }) { Host->GetOwner()->CustomTimeDilation = 1.f; }
		for (int32 I = 0; I < 3; ++I) { Fixture.Tick(Step); }
		TestTrue(TEXT("Same completion, no repeated crossings"), Marks.Num() == 2 && Clock->NumDriverSamples() == 1 &&
			Auto.Backend->Stops.Num() == 1 && Legacy.Backend->Stops.Num() == 1 && !Auto.Host->IsActiveSkill()
			&& !Legacy.Host->IsActiveSkill() && Clock->NumScheduled() == 0 && !Clock->IsDispatchEnabled());
		const uint64 Visits = Clock->NumVisits();
		Fixture.Tick(Step);
		TestTrue(TEXT("No idle walk"), Visits == Clock->NumVisits() && Visits == 5 && Clock->NumDispatches() == 5);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskWorldClockPending, "DreamSkill.Runtime.Scheduler.ManualAndDeadline",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskWorldClockPending::RunTest(const FString&)
	{
		FDskTestWorld Fixture;
		FParticipant A;
		if (!Fixture.Open(*this) || !A.Attach(Fixture.Fighter, *this) || !Fixture.BeginPlay()) { return false; }
		auto* Clock = Fixture.World.GetTestWorld()->GetSubsystem<UDreamSkillScheduler>();
		if (!Clock) { return false; }
		constexpr float Step = 1.f / 32.f;
		A.Host->bAutoAdvance = false;
		A.Host->TimeoutMs = 50;
		A.Backend->bPending = true;
		A.Host->Request(TEXT("Hand"));
		Fixture.Tick(Step);
		TestTrue(TEXT("Manual hosts still process pending timeouts"), A.Host->HasPending() && Clock->NumScheduled() == 1);
		Fixture.Tick(Step);
		TestTrue(TEXT("Deadline releases the only slot"), !A.Host->HasPending() && !Clock->IsDispatchEnabled()
			&& A.Backend->Aborts.Num() == 1 && !Clock->NumSamples());
		A.Backend->bPending = false;
		if (!A.Host->Request(TEXT("Hand")).Committed()) { return false; }
		Fixture.Tick(Step);
		TestTrue(TEXT("Manual cast stays asleep"), !Clock->IsDispatchEnabled() && !A.Host->IsComponentTickEnabled()
			&& A.Host->Snapshot().LocalMs == 0 && A.Host->AdvanceTo(A.Host->Current(), 16));
		A.Host->SetAutoAdvance(true);
		Fixture.Tick(Step);
		TestTrue(TEXT("Resume at manual cursor"), A.Host->Snapshot().LocalMs == 47 && Clock->NumScheduled() == 1);
		A.Host->SetComponentTickEnabled(false);
		Fixture.Tick(Step);
		TestTrue(TEXT("Explicit sleep"), !Clock->NumScheduled() && A.Host->Snapshot().LocalMs == 47);
		A.Host->SetComponentTickEnabled(true);
		A.Host->UnregisterComponent();
		TestTrue(TEXT("Unregistered components release the slot"), !Clock->NumScheduled());
		A.Host->RegisterComponent();
		Fixture.Tick(Step);
		TestTrue(TEXT("Registration restores running cast"), A.Host->IsWorldScheduled() && A.Host->Snapshot().LocalMs == 78);
		A.Host->SetAutoAdvance(false);
		A.Host->Unequip();
		TestTrue(TEXT("Unequip releases pending work"), !Clock->NumScheduled() && A.Backend->Live.IsEmpty());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskWorldClockPolicy, "DreamSkill.Runtime.Scheduler.TickPolicy",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskWorldClockPolicy::RunTest(const FString&)
	{
		FDskTestWorld Fixture;
		if (!Fixture.Open(*this)) { return false; }
		auto* World = Fixture.World.GetTestWorld();
		auto* Clock = World->GetSubsystem<UDreamSkillScheduler>();
		FParticipant A, B, C;
		if (!Clock || !A.Attach(Fixture.Fighter, *this) || !B.Attach(World->SpawnActor<AActor>(), *this)
			|| !C.Attach(World->SpawnActor<AActor>(), *this) || !Fixture.BeginPlay()) { return false; }
		B.Host->SetTickGroup(TG_PostPhysics);
		C.Host->SetComponentTickInterval(.1f);
		for (auto* Host : { A.Host, B.Host, C.Host }) { if (!Host->Request(TEXT("Hand")).Committed()) { return false; } }
		TestTrue(TEXT("Custom groups and intervals retain component ticks"), Clock->NumScheduled() == 1
			&& B.Host->PrimaryComponentTick.IsTickFunctionEnabled() && C.Host->PrimaryComponentTick.IsTickFunctionEnabled());
		constexpr float Step = 1.f / 32.f;
		Fixture.Tick(Step);
		A.Host->SetComponentTickInterval(.125f);
		Fixture.Tick(Step);
		TestTrue(TEXT("Interval changes transfer ownership without a second world step"), !A.Host->IsWorldScheduled()
			&& A.Host->PrimaryComponentTick.IsTickFunctionEnabled() && Clock->NumSamples() == 1 && Clock->NumScheduled() == 0);
		for (auto* Host : { A.Host, B.Host, C.Host }) { Host->Unequip(); }
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskWorldClockCallbacks, "DreamSkill.Runtime.Scheduler.CallbackIsolation",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskWorldClockCallbacks::RunTest(const FString&)
	{
		FDskTestWorld Fixture;
		if (!Fixture.Open(*this)) { return false; }
		auto* World = Fixture.World.GetTestWorld();
		auto* Clock = World->GetSubsystem<UDreamSkillScheduler>();
		FParticipant A, B, C, D;
		if (!Clock || !A.Attach(Fixture.Fighter, *this) || !B.Attach(World->SpawnActor<AActor>(), *this)
			|| !C.Attach(World->SpawnActor<AActor>(), *this) || !D.Attach(World->SpawnActor<AActor>(), *this)
			|| !Fixture.BeginPlay()) { return false; }
		for (auto* Host : { A.Host, B.Host, C.Host }) { if (!Host->Request(TEXT("Hand")).Committed()) { return false; } }
		int32 Count = 0;
		const auto Listener = A.Host->OnElapsed.AddLambda([&](FDreamSkillActionHandle Old)
		{
			++Count;
			TestTrue(TEXT("Advance this host to another generation"), A.Host->EnterAction(Old, TEXT("Release")).Committed());
			TestTrue(TEXT("Replace later host before its turn"), B.Host->EnterAction(B.Host->Current(), TEXT("Release")).Committed());
			C.Host->DestroyComponent();
			TestTrue(TEXT("Join while iterating"), D.Host->Request(TEXT("Hand")).Committed());
		});
		Fixture.Tick(.125f);
		A.Host->OnElapsed.Remove(Listener);
		TestTrue(TEXT("New generations wait for the next tick"), Count == 1 && Clock->NumVisits() == 1
			&& Clock->NumScheduled() == 3 && A.Host->Current().ActionId == TEXT("Release")
			&& B.Host->Current().ActionId == TEXT("Release") && A.Host->Snapshot().LocalMs == 0
			&& B.Host->Snapshot().LocalMs == 0 && D.Host->Snapshot().LocalMs == 0);
		Fixture.Tick(.0625f);
		TestTrue(TEXT("Compacted queue visits once"), Clock->NumVisits() == 4 && Clock->NumScheduled() == 1
			&& !A.Host->IsActiveSkill() && !B.Host->IsActiveSkill() && D.Host->Snapshot().LocalMs == 62);
		D.Host->GetOwner()->Destroy();
		Fixture.Tick(.0625f);
		TestTrue(TEXT("Last owner destroyed"), !Clock->NumScheduled() && !Clock->IsDispatchEnabled() && Clock->NumVisits() == 4);
		return !HasAnyErrors();
	}
}
#endif
