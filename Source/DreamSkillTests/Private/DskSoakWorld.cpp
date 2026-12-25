// Copyright DreamMoon. All Rights Reserved.

#include "DskSoakWorld.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && DSK_WITH_TREE

#include "DreamSkillComponent.h"
#include "DreamSkillResources.h"
#include "DreamSkillRouter.h"
#include "DreamSkillScheduler.h"
#include "DskHostTests.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/WorldSettings.h"
#include "Tests/AutomationCommon.h"
#include "UObject/GarbageCollection.h"

namespace UE::DreamSkill::Tests::Soak
{
	bool FWorldRun::Batch(int32 Limit, double BudgetSeconds, FString& Error, bool bForceMidWorldGc)
	{
		// The wrapper emulates gameplay frames and restores GFrameCounter at EndPlay.
		// Keep its entire lifetime inside this call, never across editor frames.
		FTestWorldWrapper World;
		auto Fail = [&](const TCHAR* Step)
		{
			TArray<FString> WorldErrors;
			World.AppendErrorMessages(WorldErrors);
			Error = FString::Printf(TEXT("world=%d round=%d %s %s %s"), Worlds + 1, Counts.Rounds + 1,
				Step, *Error, *FString::Join(WorldErrors, TEXT(" / ")));
			return false;
		};
		if (!World.CreateTestWorld(EWorldType::Game)) { return Fail(TEXT("create")); }
		auto* Game = World.GetTestWorld();
		// Never boot the project's playable map or its default game mode in the probe.
		Game->GetWorldSettings()->DefaultGameMode = AGameModeBase::StaticClass();
		auto* Pawn = Game->SpawnActor<AActor>();
		auto* Partner = Game->SpawnActor<AActor>();
		auto* Clock = Game->GetSubsystem<UDreamSkillScheduler>();
		auto* Cache = Game->GetSubsystem<UDreamSkillResources>();
		if (!Pawn || !Partner || !Clock || !Cache) { return Fail(TEXT("missing world dependencies")); }
		auto* Host = NewObject<UDreamSkillComponent>(Pawn);
		auto* Router = NewObject<UDreamSkillRouter>(Pawn);
		auto* Backend = NewObject<UDskAsyncTestBackend>(Host);
		// Outer is not an owning reference. Between unequip and the next Equip
		// the adapter belongs only to the fixture, including the first warmup tick.
		TStrongObjectPtr<UDskAsyncTestBackend> AdapterOwner(Backend);
		Host->RegisterComponent();
		Router->RegisterComponent();
		if (!World.BeginPlayInTestWorld()) { return Fail(TEXT("begin play")); }
		auto* PairSet = DuplicateObject<UDreamSkillSet>(Routes.Before.Set.Get(), GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UDreamSkillSet::StaticClass(), TEXT("SoakPair")));
		if (!PairSet) { return Fail(TEXT("duplicate pair set")); }
		// The runtime snapshots definitions, not this transient asset. Manual
		// UWorld::Tick can run full GC before the next use of the same set.
		TStrongObjectPtr<UDreamSkillSet> SetOwner(PairSet);
		auto& Role = PairSet->RoleDeclarations.Add(TEXT("Partner"));
		Role.Name = Role.Source = TEXT("Partner");
		Role.bExplicit = true;
		Role.Timing = EDreamSkillRoleTiming::OnCast;
		Role.Access = EDreamSkillRoleAccess::Write;

		auto Track = [this](UObject* Value)
		{
			Retired.Add(FWatch{ TWeakObjectPtr<UObject>(Value), Value->GetClass()->GetFName() });
		};
		Track(Game);
		Track(Game->GetGameInstance());
		Track(Pawn);
		Track(Partner);
		Track(Host);
		Track(Router);
		Track(Backend);
		Track(PairSet);
		Track(Clock);
		Track(Cache);

		const TWeakObjectPtr<UDskAsyncTestBackend> Observer(Backend);
		const TWeakObjectPtr<UDreamSkillSet> Source(PairSet);
		auto CollectInGap = [&]
		{
			if (!bForceMidWorldGc) { return true; }
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			// Probe via serials before calling into either object. The actor,
			// registered components and world subsystems have no test-side pins.
			for (int32 I = Retired.Num() - 10; I < Retired.Num(); ++I)
			{
				if (!Retired[I].Object.IsValid()) { return false; }
			}
			return Observer.IsValid() && Source.IsValid();
		};
		auto Table = MakeShared<FDreamSkillLeaseTable>();
		// A shared capture remains safe even if the world aborts at a failed assertion.
		const auto ImpactCount = MakeShared<int32>(0);
		Host->OnMarker.AddLambda([ImpactCount](FDreamSkillActionHandle, FName Name, int32 At)
		{
			if (Name == TEXT("Impact") && At == 40) { ++*ImpactCount; }
		});
		auto Equip = [&]
		{
			if (!Host->Equip(PairSet, Backend, Error)) { return false; }
			++Counts.Equips;
			return Host->BindRoles([Target = TWeakObjectPtr<AActor>(Partner)](
				const FDreamSkillActionHandle&, const FDreamSkillRoleDeclaration& Decl,
				TArray<FDreamSkillRoleValue>& Values, FString&)
			{
				if (Decl.Name != TEXT("Partner") || !Target.IsValid()) { return false; }
				auto& Value = Values.AddDefaulted_GetRef();
				Value.Id = 1;
				Value.Object = Target.Get();
				return true;
			}, Table);
		};
		auto Tick = [&](float Seconds)
		{
			if (!World.TickTestWorld(Seconds)) { return false; }
			++Ticks;
			SimSeconds += Seconds;
			return true;
		};

		if (!Tick(.016f) || Clock->NumScheduled() || Clock->NumVisits() || Clock->IsDispatchEnabled())
		{
			return Fail(TEXT("idle warmup scheduled unexpected work"));
		}
		if (!CollectInGap()) { return Fail(TEXT("warmup collected a live fixture object")); }
		// Use a real streamable path, but never block a world on completion.
		// Both ready and in-flight entries must relinquish their leases on teardown.
		const FSoftObjectPath Asset(TEXT("/Engine/BasicShapes/Cube.Cube"));
		const FGuid Keep = Cache->Acquire(Asset, EDreamSkillLoadTier::Background, 1024);
		if (!Keep.IsValid()) { return Fail(TEXT("preload")); }
		++ResourceAcquires;
		const int32 Base = Counts.Rounds;
		const double Start = FPlatformTime::Seconds();
		while (Counts.Rounds < Limit && Counts.Rounds - Base < 64)
		{
			if (!Routes.Play(*Host, *Router, *Backend, Counts, Error)) { return Fail(TEXT("native route")); }
			if (Host->IsRouted() || Host->IsActiveSkill() || Host->HasPending() || Host->HasQueuedRevision() ||
				Host->IsRecovering() || Backend->bEquipped || Clock->NumScheduled()) { return Fail(TEXT("router release")); }

			const FGuid Extra = Cache->Acquire(Asset, EDreamSkillLoadTier::Urgent);
			if (!Extra.IsValid() || Keep == Extra || Cache->Stats().Leases != 2 ||
				!Cache->Release(Extra) || Cache->Release(Extra) || Cache->Stats().Leases != 1 || Cache->Stats().Entries != 1)
			{
				return Fail(TEXT("asset lease balance"));
			}
			++ResourceAcquires;
			++ResourceReleases;

			if (!Equip()) { return Fail(TEXT("re-equip role owner")); }
			Host->TimeoutMs = 10;
			Backend->bPending = true;
			if (Host->Request(TEXT("Edge")).Result != EDreamSkillResult::Pending || Table->Num() != 1 ||
				Clock->NumScheduled() != 1) { return Fail(TEXT("reserve pending cast")); }
			++RoleAcquires;
			const auto Ticket = Backend->Last;
			if (!Tick(.016f) || Host->HasPending() || Table->Num() || !Backend->Aborts.Contains(Ticket.RequestId) ||
				Clock->NumScheduled()) { return Fail(TEXT("scheduled timeout")); }
			++Timeouts;
			Backend->bPending = false;
			if (!Host->Request(TEXT("Edge")).Committed() || Table->Num() != 1) { return Fail(TEXT("retry")); }
			++RoleAcquires;
			const auto Active = Host->Current();
			Backend->Resolve(Ticket, EDreamSkillResult::CommittedRunning);
			if (Host->Current() != Active || Backend->IsLive(Ticket.Handle) || Backend->Live.Num() != 1 ||
				!Backend->IsLive(Active) || Table->Num() != 1) { return Fail(TEXT("late commit stole replacement")); }
			++Counts.LateResults;
			const int32 BeforeSample = *ImpactCount;
			if (!Tick(.125f) || Host->Snapshot().LocalMs != 125 || !Tick(.125f) || Host->IsActiveSkill() ||
				*ImpactCount != BeforeSample + 1 ||
				!Backend->Live.IsEmpty() || Table->Num() || Clock->NumScheduled() || Host->Stop(Active))
			{
				return Fail(TEXT("automatic completion"));
			}
			++NormalFinishes;
			++Counts.StaleHandles;
			Host->Unequip();
			if (FPlatformTime::Seconds() - Start >= BudgetSeconds) { break; }
		}

		// Alternate pending and active EndPlay. Do not manually release the last
		// actor's role, resource lease or scheduler slot to make this test pass.
		if (!CollectInGap()) { return Fail(TEXT("collection before re-equip lost the asset or adapter")); }
		if (!Equip()) { return Fail(TEXT("equip for teardown")); }
		// From here the live host owns its equipped adapter. Neither fixture
		// pin nor the asset definition is needed for the actual teardown.
		SetOwner.Reset();
		AdapterOwner.Reset();
		const bool bPending = (Worlds & 1) != 0;
		Backend->bPending = bPending;
		const auto Result = Host->Request(TEXT("Edge")).Result;
		if (Result != (bPending ? EDreamSkillResult::Pending : EDreamSkillResult::CommittedRunning)
			|| Table->Num() != 1 || Clock->NumScheduled() != 1) { return Fail(TEXT("arm teardown")); }
		++RoleAcquires;
		if (bForceMidWorldGc)
		{
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			// The asset must be collectible now. The live adapter must not be.
			if (Source.IsValid(true, true) || !Observer.IsValid() || !Backend->bEquipped ||
				!Host->IsWorldScheduled() || Table->Num() != 1)
			{
				return Fail(TEXT("host lifetime is not independent of the test fixture"));
			}
		}
		const FGuid PendingId = Backend->Last.RequestId;
		Dispatches += Clock->NumDispatches();
		Visits += Clock->NumVisits();
		Samples += Clock->NumSamples();
		// Observe the ledger without extending the world or the cache lifetime.
		const TWeakObjectPtr<UDreamSkillResources> CacheLedger(Cache);
		if (!World.EndPlayInTestWorld()) { return Fail(TEXT("end play")); }
		ResidualRoles += Table->Num();
		ResidualHandles += Backend->Live.Num() + int32(Host->HasPending()) + int32(Host->IsActiveSkill());
		ResidualScheduled += Clock->NumScheduled();
		if (bPending && Backend->Aborts.Contains(PendingId)) { ++EndPlayAborts; }
		if (ResidualRoles || ResidualHandles || ResidualScheduled || Backend->bEquipped ||
			(bPending && !Backend->Aborts.Contains(PendingId))) { return Fail(TEXT("EndPlay retained a cast")); }
		if (!World.DestroyTestWorld(false)) { return Fail(TEXT("destroy world")); }
		const auto* Deinitialized = CacheLedger.Get(true);
		if (!Deinitialized) { return Fail(TEXT("resource ledger unavailable for teardown inspection")); }
		const auto Final = Deinitialized->Stats();
		ResidualResources += Final.Leases + Final.Entries;
		if (ResidualResources || Final.Loading || Final.Queued || Final.RetainedBytes || Final.PinnedBytes)
		{
			return Fail(TEXT("deinitialized resource ledger still populated"));
		}
		++ResourceReleases;
		++Worlds;
		return true;
	}

	bool FWorldRun::CheckCollection(FString& Error)
	{
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		++Collections;
		for (const auto& Watch : Retired)
		{
			// The thread-safe weak test checks the object serial, not merely its
			// pending-kill bit. A logically destroyed but referenced object fails.
			if (Watch.Object.IsValid(true, true))
			{
				++Survivors;
				if (Error.IsEmpty()) { Error = TEXT("Still referenced after full GC: ") + Watch.Type.ToString(); }
			}
			else { ++Collected; }
		}
		Retired.Reset();
		return Survivors == 0;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskSoakMidWorldCollection, "DreamSkill.Stability.MidWorldGC",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskSoakMidWorldCollection::RunTest(const FString&)
	{
		FWorldRun Run;
		FString Error;
		if (!Run.Routes.Prepare(Error) || !Run.Batch(3, MAX_dbl, Error, true) ||
			!Run.Batch(6, MAX_dbl, Error, true) || !Run.CheckCollection(Error))
		{
			AddError(Error);
			return false;
		}
		return TestTrue(TEXT("Active and pending EndPlay release all probes after fixture pins are gone"),
			Run.EndPlayAborts == 1 && Run.Collected == 20 && !Run.Survivors && !Run.ResidualRoles && !Run.ResidualHandles);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskSoakWorldLifecycle, "DreamSkill.Stability.WorldLifecycle",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskSoakWorldLifecycle::RunTest(const FString&)
	{
		FWorldRun Run;
		FString Error;
		if (!Run.Routes.Prepare(Error) || !Run.Batch(3, 5., Error) || !Run.Batch(6, 5., Error) || !Run.CheckCollection(Error))
		{
			AddError(Error);
			return false;
		}
		TestTrue(TEXT("Worlds ended with both pending and active requests"), Run.Counts.Rounds == 6 &&
			Run.EndPlayAborts == 1 && Run.Collected == 20 && Run.ResourceAcquires == Run.ResourceReleases);
		return !HasAnyErrors();
	}
}
#endif
