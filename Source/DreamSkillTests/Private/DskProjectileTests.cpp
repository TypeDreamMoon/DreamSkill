// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillProjectile.h"

#include "Components/SphereComponent.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Projectile
{
	static void AddBody(AActor& Actor, double X, ECollisionChannel Channel)
	{
		auto* Body = NewObject<USphereComponent>(&Actor);
		Body->InitSphereRadius(4.f);
		Body->SetGenerateOverlapEvents(false);
		Body->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Body->SetCollisionObjectType(Channel);
		Body->SetCollisionResponseToAllChannels(ECR_Block);
		if (!Actor.GetRootComponent()) { Actor.SetRootComponent(Body); }
		else { Body->SetupAttachment(Actor.GetRootComponent()); }
		Body->SetRelativeLocation(FVector(X, 0., 0.));
		Body->RegisterComponent();
	}

	IMPLEMENT_COMPLEX_AUTOMATION_TEST(FDskProjectileTests, "DreamSkill.Combat.Projectile",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	void FDskProjectileTests::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
	{
		for (const TCHAR* Case : { TEXT("Flight30"), TEXT("Flight60"), TEXT("Flight120"), TEXT("LongFrame"),
			TEXT("Blocked"), TEXT("TargetLost"), TEXT("Expired"), TEXT("Removed"), TEXT("OncePerTarget"),
			TEXT("Reject"), TEXT("ReentrantDestroy") })
		{
			Names.Add(Case);
			Commands.Add(Case);
		}
	}

	bool FDskProjectileTests::RunTest(const FString& Case)
	{
		using EEnd = EDreamSkillProjectileEnd;
		TArray<AActor*> Hits;
		TArray<EEnd> Endings;
		FVector FinalLocation = FVector::ZeroVector;
		FTestWorldWrapper Fixture;
		if (!Fixture.CreateTestWorld(EWorldType::Game) || !Fixture.BeginPlayInTestWorld()) { return false; }
		UWorld* World = Fixture.GetTestWorld();
		if (!TestNotNull(TEXT("Sweep requires physics"), World->GetPhysicsScene())) { return false; }
		auto* Caster = World->SpawnActor<AActor>();
		auto* Ally = World->SpawnActor<AActor>();
		auto* First = World->SpawnActor<AActor>();
		auto* Second = World->SpawnActor<AActor>();
		if (!Caster || !Ally || !First || !Second) { return false; }
		AddBody(*Caster, 0., ECC_Pawn);
		AddBody(*Ally, 80., ECC_Pawn);
		AddBody(*First, 257., ECC_Pawn);
		AddBody(*First, 3., ECC_Pawn);
		AddBody(*Second, 425., ECC_Pawn);
		if (Case == TEXT("Blocked"))
		{
			auto* Wall = World->SpawnActor<AActor>();
			if (!Wall) { return false; }
			AddBody(*Wall, 180., ECC_WorldStatic);
		}

		FDreamSkillDefinition Skill;
		Skill.SkillId = TEXT("ChargedBow");
		Skill.Entry = TEXT("Release");
		auto& Action = Skill.Actions.AddDefaulted_GetRef();
		Action.Id = Skill.Entry;
		Action.DurationMs = 450;
		auto& Arrow = Skill.Projectiles.AddDefaulted_GetRef();
		Arrow.Id = TEXT("Arrow");
		Arrow.Actor = TEXT("BP_WindArrow");
		Arrow.SpeedCmPerSecond = 4800.f;
		Arrow.LifetimeMs = Case == TEXT("Expired") ? 50 : 3000;
		Arrow.Policy = Case == TEXT("OncePerTarget") ? TEXT("OncePerTarget") : TEXT("FirstTarget");
		Arrow.Filter = TEXT("Enemy");
		Arrow.Effect = TEXT("GE_PhysicalDamage");
		FDreamSkillPublication Publication;
		FDreamSkillExecution Execution;
		FString Error;
		if (!Publication.Publish(Skill, Error) || !Execution.Begin(FGuid::NewGuid(), Publication))
		{
			AddError(TEXT("Launch execution failed ") + Error);
			return false;
		}
		const auto Original = Execution.GetHandle();
		FDreamSkillProjectileLaunch Launch;
		Launch.Caster = Caster;
		Launch.SkillId = Skill.SkillId;
		Launch.Handle = Original;
		Launch.Definition = Execution.GetDefinition()->Projectiles[0];
		Launch.Direction = FVector(5., 0., 0.);
		Launch.Power = 240.f;
		Launch.Snapshot.Add(TEXT("Charge"), 0.8f);
		Launch.IsTarget = [Ally](AActor& Other) { return &Other != Ally; };
		Launch.bAutoAdvance = Case != TEXT("OncePerTarget");
		if (Case == TEXT("TargetLost")) { Launch.Target = First; }
		if (Case == TEXT("Reject"))
		{
			auto Invalid = Launch;
			Invalid.Class = AActor::StaticClass();
			TestNull(TEXT("Incompatible class cannot silently use the native default"), ADreamSkillProjectileActor::Spawn(Invalid));
			Invalid = Launch;
			Invalid.Direction = FVector::ZeroVector;
			TestNull(TEXT("No direction"), ADreamSkillProjectileActor::Spawn(Invalid));
			Invalid = Launch;
			Invalid.Definition.LifetimeMs = 0;
			TestNull(TEXT("No lifetime"), ADreamSkillProjectileActor::Spawn(Invalid));
			Launch.Target = First;
			First->Destroy();
			TestNull(TEXT("Stale lock"), ADreamSkillProjectileActor::Spawn(Launch));
			return true;
		}

		auto* Shot = ADreamSkillProjectileActor::Spawn(Launch);
		if (!TestNotNull(TEXT("Spawn arrow"), Shot)) { return false; }
		TestTrue(TEXT("Caster owns the projectile"), Shot->GetOwner() == Caster);
		Shot->OnHit.AddLambda([&, Shot, Original, Caster](const FDreamSkillProjectileLaunch& Data, const FHitResult& Impact)
		{
			Hits.Add(Impact.GetActor());
			TestTrue(TEXT("Attribution outlives cast"), Data.Handle == Original && Data.Caster.Get() == Caster);
			TestTrue(TEXT("Release values pinned"), Data.Power == 240.f && Data.Snapshot.FindRef(TEXT("Charge")) == 0.8f);
			TestTrue(TEXT("Effect pinned"), Data.Definition.Effect == TEXT("GE_PhysicalDamage"));
			if (Case == TEXT("ReentrantDestroy")) { Shot->Destroy(); }
		});
		Shot->OnFinished.AddLambda([&, Shot](const FDreamSkillProjectileLaunch&, EEnd Reason)
		{
			Endings.Add(Reason);
			FinalLocation = Shot->GetActorLocation();
		});

		TestTrue(TEXT("Release ends before contact"), Execution.Finish(Original));
		Launch.Snapshot.Reset();
		Launch.Power = 0.f;
		Launch.Definition.Effect = NAME_None;
		Arrow.SpeedCmPerSecond = 1.f;
		++Skill.Version;
		TestTrue(TEXT("Publish next version"), Publication.Publish(Skill, Error));

		EEnd Expected = EEnd::Hit;
		if (Case == TEXT("Removed")) { Expected = EEnd::Removed; Shot->Destroy(); }
		else if (Case == TEXT("TargetLost")) { Expected = EEnd::TargetLost; First->Destroy(); }
		else if (Case == TEXT("Expired")) { Expected = EEnd::Expired; }
		else if (Case == TEXT("Blocked")) { Expected = EEnd::Blocked; }
		else if (Case == TEXT("OncePerTarget"))
		{
			Expected = EEnd::Expired;
			if (!Fixture.TickTestWorld(0.2f)) { return false; }
			TestTrue(TEXT("Manual projectile ignores world tick"), Hits.IsEmpty() && Shot->GetActorLocation().IsZero());
			Shot->AdvanceFlight(0.054);
			TestTrue(TEXT("Deduplicate two components"), Hits.Num() == 1 && Hits[0] == First);
			Shot->AdvanceFlight(4.);
			TestTrue(TEXT("No repeated contact on next sweep"), Hits.Num() == 2 && Hits[1] == Second);
		}
		if (Case != TEXT("OncePerTarget") && Case != TEXT("Removed"))
		{
			Shot->AdvanceFlight(4.);
			TestTrue(TEXT("Automatic projectile ignores manual clock"), Endings.IsEmpty());
			const int32 FPS = Case.StartsWith(TEXT("Flight")) ? FCString::Atoi(*Case.Mid(6)) : 4;
			for (int32 Frame = 0; Frame <= FPS / 4; ++Frame)
			{
				if (!Fixture.TickTestWorld(1.f / FPS)) { return false; }
				if (Expected == EEnd::Hit && Case.StartsWith(TEXT("Flight")))
				{
					// 257 cm to the target center minus both sphere radii.
					const bool bReached = (Frame + 1) * 4800 >= 250 * FPS;
					TestEqual(TEXT("Impact at the first frame crossing 250 cm"), Hits.Num(), bReached ? 1 : 0);
				}
			}
		}
		TestTrue(TEXT("One terminal notification with expected reason"), Endings.Num() == 1 && Endings[0] == Expected);
		TestFalse(TEXT("Released world actor"), IsValid(Shot));
		if (Expected == EEnd::Hit)
		{
			TestTrue(TEXT("Nearest eligible actor only"), Hits.Num() == 1 && Hits[0] == First);
		}
		else if (Case != TEXT("OncePerTarget")) { TestTrue(TEXT("No effects for non-hit termination"), Hits.IsEmpty()); }
		if (Case == TEXT("Expired"))
		{
			TestTrue(TEXT("Long frame stops at lifetime before enemy"), FinalLocation.Equals(FVector(240., 0., 0.), 0.01));
		}
		return true;
	}
}
#endif
