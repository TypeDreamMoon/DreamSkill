// Copyright DreamMoon. All Rights Reserved.

#include "DskScaleWorld.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SphereComponent.h"
#include "DreamSkillCombatComponent.h"
#include "DreamSkillComponent.h"
#include "DreamSkillProjectBackend.h"
#include "DreamSkillScheduler.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Tests::Scale
{
	// A complete two-generation attack, one point contact on each generation.
	// At 64 Hz the second sample crosses 24 ms, and the fourth crosses 60 ms.
	static UDreamSkillSet* MakeSet()
	{
		auto* Set = NewObject<UDreamSkillSet>();
		Set->SetId = TEXT("ScaleFixture");
		Set->Backend = TEXT("ScaleBackend");
		Set->FrameRate = FRun::TickRate;
		auto* Asset = NewObject<UDreamSkillAsset>(Set);
		auto& Skill = Asset->Definition;
		Skill.SkillId = TEXT("TwoCuts");
		Skill.Ability = TEXT("ScaleStrike");
		Skill.Entry = TEXT("Open");
		auto& Hit = Skill.Hits.AddDefaulted_GetRef();
		Hit.Id = TEXT("Edge");
		Hit.Origin = TEXT("Self");
		Hit.RadiusCm = 50.f;
		Hit.Effect = TEXT("Contact");
		Hit.Power = TEXT("1");
		for (const auto Name : {FName(TEXT("Open")), FName(TEXT("Close"))})
		{
			auto& Action = Skill.Actions.AddDefaulted_GetRef();
			Action.Id = Name;
			Action.DurationMs = 60;
			auto& Event = Action.HitEvents.AddDefaulted_GetRef();
			Event.Hit = Hit.Id;
			Event.StartMs = 24;
		}
		Set->Skills.Add(TEXT("Blade"), Asset);
		return Set;
	}

	struct FCounts
	{
		int32 Starts = 0, Entries = 0, Ends = 0, Contacts = 0, Finished = 0, Resets = 0;
		bool bInvalid = false;

		bool Matches(int32 Cycles) const
		{
			return !bInvalid && Starts == Cycles && Finished == Cycles && Entries == Cycles * 2 &&
				Ends == Entries && Contacts == Entries && Resets == 0;
		}
	};

	struct FUnit
	{
		AActor* Owner = nullptr;
		AActor* Victim = nullptr;
		UDreamSkillComponent* Host = nullptr;
		UDreamSkillCombatComponent* Driver = nullptr;
		TSharedRef<FCounts> Counts = MakeShared<FCounts>();

		static AActor* Spawn(UWorld& World, FVector Center)
		{
			AActor* Actor = World.SpawnActor<AActor>();
			if (!Actor) { return nullptr; }
			auto* Shape = NewObject<USphereComponent>(Actor);
			Actor->SetRootComponent(Shape);
			Shape->InitSphereRadius(8.f);
			Shape->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			Shape->SetCollisionObjectType(ECC_Pawn);
			Shape->SetCollisionResponseToAllChannels(ECR_Block);
			Shape->SetGenerateOverlapEvents(false);
			Shape->RegisterComponent();
			Shape->SetWorldLocation(Center);
			return Shape->IsPhysicsStateCreated() ? Actor : nullptr;
		}

		bool Open(UWorld& World, int32 Index, UDreamSkillSet& Set, FRun& Run, FString& Error)
		{
			// Isolated lanes exercise real broad-phase queries, not N² overlapping targets.
			const FVector Location((Index % 25) * 300., (Index / 25) * 300., 100.);
			Owner = Spawn(World, Location);
			Victim = Spawn(World, Location + FVector(32., 0., 0.));
			if (!Owner || !Victim) { Error = TEXT("Query bodies unavailable"); return false; }
			Host = NewObject<UDreamSkillComponent>(Owner);
			Host->RegisterComponent();
			if (!Run.bScheduled && !Host->UseWorldScheduler(false)) { Error = TEXT("Component tick opt-out failed"); return false; }
			Driver = NewObject<UDreamSkillCombatComponent>(Owner);
			Driver->RegisterComponent();
			const auto Log = Counts;
			FDreamSkillProjectHooks Hooks;
			Hooks.Validate = [](const FDreamSkillRequest&) -> FName { return NAME_None; };
			Hooks.Commit = [Log](const FDreamSkillRequest& Request) -> FName
			{
				Log->Starts += !Request.bInternal;
				Log->bInvalid |= Request.Handle.Generation != (Request.bInternal ? 2u : 1u);
				++Log->Entries;
				return NAME_None;
			};
			Hooks.End = [Log](const FDreamSkillActionHandle&, bool bCancelled)
			{
				Log->bInvalid |= bCancelled;
				++Log->Ends;
			};
			Hooks.Reset = [Log] { ++Log->Resets; };
			auto* Backend = UDreamSkillProjectBackend::Create(*Host, Set.Backend, MoveTemp(Hooks));
			if (!Backend || !Host->Equip(&Set, Backend, Error) || !Driver->Bind(Host)) { return false; }
			Host->OnFinished.AddLambda([Log](FDreamSkillActionHandle) { ++Log->Finished; });
			Driver->ApplyEffect = [Log, Target = TWeakObjectPtr<AActor>(Victim)](const FDreamSkillImpact& Impact)
			{
				Log->bInvalid |= Impact.Target != Target || Impact.Effect != TEXT("Contact") || Impact.Power != 1.f ||
					Impact.Handle.Generation != uint32(1 + Log->Contacts % 2);
				++Log->Contacts;
				return true;
			};
			// Shallow struct footprint, explicitly excluding allocator slack, physics and shared assets.
			for (UObject* Object : TArray<UObject*>{Owner, Victim, Owner->GetRootComponent(), Victim->GetRootComponent(), Host, Driver, Backend})
			{
				Run.ObjectBytes += Object->GetClass()->GetStructureSize();
			}
			return true;
		}
	};

	static double Milliseconds(double Start) { return (FPlatformTime::Seconds() - Start) * 1000.; }

	bool Measure(FAutomationTestBase& Test, int32 Units, int32 Active, int32 Cycles, bool bScheduled, FRun& Out)
	{
		Out = {};
		Out.Units = Units;
		Out.Active = Active;
		Out.Cycles = Cycles;
		Out.bScheduled = bScheduled;
		auto Fail = [&](const FString& What)
		{
			Test.AddError(FString::Printf(TEXT("Scale %s %d/%d: %s"), bScheduled ? TEXT("scheduler") : TEXT("component"), Active, Units, *What));
			return false;
		};
		if (Active < 1 || Active > Units || Cycles < 1 || Units > 500 || Cycles > 120) { return Fail(TEXT("Invalid workload")); }

		FTestWorldWrapper Fixture;
		if (!Fixture.CreateTestWorld(EWorldType::Game)) { Fixture.ForwardErrorMessages(&Test); return false; }
		auto& World = *Fixture.GetTestWorld();
		// Never run the current project's gameplay mode as part of this fixture.
		World.GetWorldSettings()->DefaultGameMode = AGameModeBase::StaticClass();
		auto* Scheduler = World.GetSubsystem<UDreamSkillScheduler>();
		if (!Scheduler) { return Fail(TEXT("World scheduler missing")); }
		TStrongObjectPtr<UDreamSkillSet> Set(MakeSet());
		const auto Before = FPlatformMemory::GetStats();
		const double StartSetup = FPlatformTime::Seconds();
		TArray<FUnit> Fighters;
		Fighters.SetNum(Units);
		FString Error;
		for (int32 I = 0; I < Units; ++I)
		{
			if (!Fighters[I].Open(World, I, *Set.Get(), Out, Error)) { return Fail(TEXT("Spawn/equip/bind failed: ") + Error); }
		}
		if (!Fixture.BeginPlayInTestWorld()) { Fixture.ForwardErrorMessages(&Test); return false; }
		Out.SetupMs = Milliseconds(StartSetup);
		const float Delta = 1.f / FRun::TickRate;
		auto Tick = [&] { return Fixture.TickTestWorld(Delta); };
		for (int32 I = 0; I < 6; ++I) { if (!Tick()) { return Fail(TEXT("Warmup tick failed")); } }
		const uint64 BeforeIdle = Scheduler->NumVisits();
		for (int32 I = 0; I < Cycles * FRun::FramesPerCycle; ++I)
		{
			const double Start = FPlatformTime::Seconds();
			if (!Tick()) { return Fail(TEXT("Idle tick failed")); }
			Out.Idle.Add(Milliseconds(Start));
		}
		Out.IdleVisits = Scheduler->NumVisits() - BeforeIdle;
		if (Scheduler->NumScheduled() || Scheduler->IsDispatchEnabled() || Out.IdleVisits) { return Fail(TEXT("Idle hosts still scheduled")); }

		uint64 Visits = 0, Samples = 0, DriverSamples = 0, Dispatches = 0;
		for (int32 Cycle = -FRun::WarmupCycles; Cycle < Cycles; ++Cycle)
		{
			if (Cycle == 0)
			{
				Visits = Scheduler->NumVisits();
				Samples = Scheduler->NumSamples();
				DriverSamples = Scheduler->NumDriverSamples();
				Dispatches = Scheduler->NumDispatches();
				const auto After = FPlatformMemory::GetStats();
				Out.PhysicalChange = int64(After.UsedPhysical) - int64(Before.UsedPhysical);
				Out.VirtualChange = int64(After.UsedVirtual) - int64(Before.UsedVirtual);
				for (auto& Unit : Fighters) { *Unit.Counts = {}; }
			}
			for (int32 Frame = 0; Frame < FRun::FramesPerCycle; ++Frame)
			{
				double EntryMs = 0.;
				if (Frame == 0 || Frame == 2)
				{
					const double Start = FPlatformTime::Seconds();
					for (int32 I = 0; I < Active; ++I)
					{
						auto* H = Fighters[I].Host;
						const auto Reply = Frame == 0 ? H->Request(TEXT("Blade")) : H->EnterAction(H->Current(), TEXT("Close"));
						if (!Reply.Committed()) { return Fail(TEXT("Action denied: ") + Reply.Reason.ToString()); }
					}
					EntryMs = Milliseconds(Start);
					if (Cycle >= 0) { (Frame == 0 ? Out.Requests : Out.Handoffs).Add(EntryMs); }
					if (Scheduler->NumScheduled() != (bScheduled ? Active : 0)) { return Fail(TEXT("Active population mismatch")); }
				}

				const double Start = FPlatformTime::Seconds();
				if (!Tick()) { return Fail(TEXT("Active tick failed")); }
				const double Elapsed = Milliseconds(Start);
				if (Cycle >= 0)
				{
					Out.ActiveFrame.Add(Elapsed + EntryMs);
					if (Frame == 1 || Frame == 3) { Out.ContactsTick.Add(Elapsed); }
					else if (Frame == 5) { Out.Completion.Add(Elapsed); }
					else { Out.Advancing.Add(Elapsed); }
				}
			}
			const int32 Expected = Cycle < 0 ? Cycle + FRun::WarmupCycles + 1 : Cycle + 1;
			if (Scheduler->NumScheduled()) { return Fail(TEXT("Completed hosts did not sleep")); }
			for (int32 I = 0; I < Units; ++I)
			{
				auto& Unit = Fighters[I];
				if (!Unit.Counts->Matches(I < Active ? Expected : 0) || Unit.Host->IsActiveSkill() || Unit.Host->HasPending()
					|| Unit.Host->IsRecovering() || !Unit.Driver->Stats().Fault.IsNone() ||
					(I < Active && (Unit.Driver->Stats().Samples != 1 || Unit.Driver->Stats().Confirmed != 1)))
				{
					return Fail(FString::Printf(TEXT("Cycle %d unit %d: start/entry/end/contact/finish %d/%d/%d/%d/%d: %s"),
						Cycle, I, Unit.Counts->Starts, Unit.Counts->Entries, Unit.Counts->Ends, Unit.Counts->Contacts,
						Unit.Counts->Finished, *Unit.Driver->LastError()));
				}
			}
		}
		Out.Visits = Scheduler->NumVisits() - Visits;
		Out.Samples = Scheduler->NumSamples() - Samples;
		Out.DriverSamples = Scheduler->NumDriverSamples() - DriverSamples;
		Out.Dispatches = Scheduler->NumDispatches() - Dispatches;
		const uint64 ExpectedSamples = bScheduled ? uint64(Active) * Cycles * FRun::FramesPerCycle : 0;
		const uint64 ExpectedDispatches = bScheduled ? uint64(Cycles) * FRun::FramesPerCycle : 0;
		if (Out.Samples != ExpectedSamples || Out.Visits != ExpectedSamples || Out.DriverSamples != ExpectedSamples ||
			Out.Dispatches != ExpectedDispatches)
		{
			return Fail(FString::Printf(TEXT("Unexpected scheduler work, visits/clock/driver/dispatch %llu/%llu/%llu/%llu"),
				Out.Visits, Out.Samples, Out.DriverSamples, Out.Dispatches));
		}

		const double StartEnd = FPlatformTime::Seconds();
		for (auto& Unit : Fighters)
		{
			auto& C = *Unit.Counts;
			Out.Starts += C.Starts;
			Out.Entries += C.Entries;
			Out.Ends += C.Ends;
			Out.Contacts += C.Contacts;
			Out.Finished += C.Finished;
			Unit.Host->Unequip();
			Out.Resets += C.Resets;
			Out.Removed += Unit.Owner->Destroy();
			Out.Removed += Unit.Victim->Destroy();
		}
		Out.TeardownMs = Milliseconds(StartEnd);
		if (!Tick() || Scheduler->NumScheduled() || Out.Removed != Units * 2 || Out.Resets != Units)
		{
			return Fail(TEXT("Actor or backend teardown mismatch"));
		}
		return true;
	}
}
#endif
