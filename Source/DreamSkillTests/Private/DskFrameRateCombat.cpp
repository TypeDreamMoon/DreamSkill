// Copyright DreamMoon. All Rights Reserved.

#include "DskFrameRateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && DSK_WITH_TREE

#include "DreamSkillCombatComponent.h"
#include "DreamSkillComponent.h"
#include "DreamSkillProjectBackend.h"
#include "DskTestWorld.h"
#include "Components/SphereComponent.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Tests::Rate
{
	static AActor* Target(UWorld& World, FVector Location)
	{
		AActor* Actor = World.SpawnActor<AActor>();
		if (!Actor) { return nullptr; }
		auto* Shape = NewObject<USphereComponent>(Actor);
		Actor->SetRootComponent(Shape);
		Shape->InitSphereRadius(4.f);
		Shape->SetGenerateOverlapEvents(false);
		Shape->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Shape->SetCollisionObjectType(ECC_Pawn);
		Shape->SetCollisionResponseToAllChannels(ECR_Block);
		Shape->RegisterComponent();
		Actor->SetActorLocation(Location);
		return Shape->IsPhysicsStateCreated() ? Actor : nullptr;
	}

	static UDreamSkillSet* StrikeFixture()
	{
		auto* Set = NewObject<UDreamSkillSet>();
		Set->SetId = TEXT("RateFixture");
		Set->Backend = TEXT("RateTest");
		auto* Asset = NewObject<UDreamSkillAsset>(Set);
		Set->Skills.Add(TEXT("Cast"), Asset);
		auto& Skill = Asset->Definition;
		Skill.SkillId = TEXT("Cross");
		Skill.Ability = TEXT("Strike");
		Skill.Entry = TEXT("Swing");
		Skill.Cost.Add(TEXT("Energy"), 3.f);

		auto& Blade = Skill.Hits.AddDefaulted_GetRef();
		Blade.Id = TEXT("Arc");
		Blade.Shape = EDreamSkillHitShape::SocketSweep;
		Blade.RadiusCm = 4;
		Blade.From = TEXT("Root");
		Blade.To = TEXT("Tip");
		Blade.Effect = TEXT("Cut");

		auto& Dart = Skill.Projectiles.AddDefaulted_GetRef();
		Dart.Id = TEXT("Dart");
		Dart.Actor = TEXT("DartActor");
		Dart.SpeedCmPerSecond = 1000.f;
		Dart.LifetimeMs = 500;
		Dart.Policy = TEXT("FirstTarget");
		Dart.Effect = TEXT("Burst");

		auto& Swing = Skill.Actions.AddDefaulted_GetRef();
		Swing.Id = Skill.Entry;
		Swing.DurationMs = 520;
		Swing.Markers.Add(TEXT("Start"), 0);
		Swing.Markers.Add(TEXT("Open"), 40);
		Swing.Markers.Add(TEXT("Close"), 120);
		Swing.Markers.Add(TEXT("Fire"), 125);
		Swing.Markers.Add(TEXT("EndMark"), 520);
		auto& Sweep = Swing.HitEvents.AddDefaulted_GetRef();
		Sweep.Hit = Blade.Id;
		Sweep.StartMs = 40;
		Sweep.EndMs = 120;
		Sweep.EveryMs = 20;
		auto& Spawn = Swing.Clips.AddDefaulted_GetRef();
		Spawn.Track = TEXT("projectile");
		Spawn.Verb = TEXT("spawn");
		Spawn.Arguments = TEXT("Dart at Wrist toward Aim");
		Spawn.StartMs = 125;
		return Set;
	}

	static bool TestStrike(FAutomationTestBase& Test, TConstArrayView<int32> Times, FResult& Result, bool bAutomatic)
	{
		FDskTestWorld Fixture;
		if (!Fixture.Open(Test) || !Fixture.BeginPlay()) { return false; }
		auto* World = Fixture.World.GetTestWorld();
		auto* BladeTarget = Target(*World, FVector(293, 0, 0));
		auto* DartTarget = Target(*World, FVector(95, 500, 0));
		if (!Test.TestTrue(TEXT("Physical targets"), BladeTarget && DartTarget)) { return false; }

		auto* Host = NewObject<UDreamSkillComponent>(Fixture.Fighter);
		Host->bAutoAdvance = bAutomatic;
		Host->RegisterComponent();
		auto* Combat = NewObject<UDreamSkillCombatComponent>(Fixture.Fighter);
		Combat->RegisterComponent();
		TWeakObjectPtr<ADreamSkillProjectileActor> Flight;
		TArray<int32> Markers;
		int32 Clock = 0, Launches = 0, Stops = 0;
		int32 Balance = 10;
		ON_SCOPE_EXIT
		{
			if (Flight.IsValid()) { Flight->Destroy(); }
			Host->Unequip();
			Host->OnMarker.Clear();
			Combat->OnProjectile.Clear();
			Combat->ApplyEffect = nullptr;
		};
		FDreamSkillProjectHooks Hooks;
		Hooks.Validate = [](const FDreamSkillRequest&) -> FName { return NAME_None; };
		Hooks.Commit = [&](const FDreamSkillRequest& Req) -> FName
		{
			++Result.Paid;
			Balance -= int32(Req.Definition->Cost.FindRef(TEXT("Energy")));
			return NAME_None;
		};
		Hooks.End = [&](const FDreamSkillActionHandle&, bool) { ++Stops; };
		auto* Set = StrikeFixture();
		auto* Backend = UDreamSkillProjectBackend::Create(*Host, Set->Backend, MoveTemp(Hooks));
		FString Error;
		if (!Host->Equip(Set, Backend, Error) || !Combat->Bind(Host))
		{
			Test.AddError(TEXT("Rate combat equipment: ") + Error);
			return false;
		}
		Host->OnMarker.AddLambda([&](FDreamSkillActionHandle, FName, int32 At) { Markers.Add(At); });
		Combat->PoseAt = [](FName Socket, double At, FTransform& Pose)
		{
			Pose = FTransform(FVector((At - 40.) * 4., Socket == TEXT("Root") ? -30. : 30., 0.));
			return true;
		};
		Combat->Aim = [](FName, FName, double, FVector& Origin, FVector& Direction)
		{
			Origin = FVector(0, 500, 0);
			Direction = FVector::ForwardVector;
			return true;
		};
		Combat->ApplyEffect = [&](const FDreamSkillImpact& Impact)
		{
			if (Impact.Effect == TEXT("Cut") && Impact.Target.Get() == BladeTarget) { Result.SweepMs = Impact.AtMs; }
			else if (Impact.Effect == TEXT("Burst") && Impact.Target.Get() == DartTarget) { Result.ContactMs = Clock; }
			else { Test.AddError(TEXT("Unexpected collision in ") + Result.Name); return false; }
			++Result.Hits;
			return true;
		};
		Combat->OnProjectile.AddLambda([&](ADreamSkillProjectileActor* Shot)
		{
			++Launches;
			Result.FireMs = Clock;
			Flight = Shot;
			Shot->OnFinished.AddLambda([&](const FDreamSkillProjectileLaunch&, EDreamSkillProjectileEnd Reason)
			{
				if (Reason == EDreamSkillProjectileEnd::Hit) { ++Result.Cleanup; }
			});
		});
		const auto Reply = Host->Request(TEXT("Cast"));
		if (!Reply.Committed()) { Test.AddError(TEXT("Strike denied: ") + Reply.Reason.ToString()); return false; }
		const auto Handle = Host->Current();
		int32 ExpectedContact = 0;
		for (const int32 Time : Times)
		{
			if (Clock >= 520) { break; }
			const int32 Last = Clock;
			Clock = bAutomatic ? Time : FMath::Min(Time, 520);
			const int32 Step = Clock - Last;
			Result.MaxStepMs = FMath::Max(Result.MaxStepMs, Step);
			++Result.Ticks;
			if (!Fixture.Tick(float(Step) * .001f) || (!bAutomatic && !Host->AdvanceTo(Handle, Clock)))
			{
				Test.AddError(TEXT("Advance failed: ") + Result.Name + TEXT(" ") + Combat->LastError());
				return false;
			}
			// The projectile needs 95 - 4 - 3 = 88 cm after the 125 ms launch.
			if (!ExpectedContact && Clock >= 213) { ExpectedContact = Clock; }
			if (Flight.IsValid() && Clock < 213)
			{
				const double Drift = FMath::Abs(Flight->GetActorLocation().X - (Clock - 125.));
				Result.FlightErrorCm = FMath::Max(Result.FlightErrorCm, Drift);
			}
		}
		Result.Samples = Combat->Stats().Samples;
		Result.Closing = Combat->Stats().ClosingSweeps;
		Result.Markers = Markers.Num();
		const TArray<int32> ExpectedMarkers{ 0, 40, 120, 125, 520 };
		const bool bStopped = bAutomatic ? !Host->IsActiveSkill() : Host->Stop(Handle, false);
		Test.TestTrue(Result.Name + TEXT(" ordered markers including endpoints"), Markers == ExpectedMarkers);
		Test.TestTrue(Result.Name + TEXT(" exact-once debit and retirement"), bStopped && Balance == 7 && Result.Paid == 1 && Stops == 1);
		Test.TestTrue(Result.Name + TEXT(" continuous blade hit during the closing sweep"),
			Result.Samples == 4 && Result.Closing == 1 && Result.SweepMs > 100. && Result.SweepMs < 120.);
		Test.TestTrue(FString::Printf(TEXT("%s impact at first crossing %d, observed %d, peak drift %.5f cm"),
			*Result.Name, ExpectedContact, Result.ContactMs, Result.FlightErrorCm),
			Launches == 1 && Result.Hits == 2 && Result.Cleanup == 1 && !Flight.IsValid() &&
			Result.FlightErrorCm < (bAutomatic ? 1.01 : .01) && ExpectedContact && Result.ContactMs == ExpectedContact);
		return !Test.HasAnyErrors();
	}

	bool RunCombat(FAutomationTestBase& Test, TConstArrayView<int32> Times, FResult& Result)
	{
		return TestStrike(Test, Times, Result, false);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskRateBirthTick, "DreamSkill.FrameRate.BirthTick",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskRateBirthTick::RunTest(const FString&)
	{
		// Tick the owner and the new projectile through real engine tick groups. At 167 ms
		// the active projectile must have travelled only 42 cm, even if the newly-spawned
		// tick group revisits it before this same world tick returns.
		const int32 Times[]{ 167, 200, 225, 400, 545 };
		FResult Result;
		Result.Name = TEXT("WorldTick");
		return TestStrike(*this, Times, Result, true);
	}
}
#endif
