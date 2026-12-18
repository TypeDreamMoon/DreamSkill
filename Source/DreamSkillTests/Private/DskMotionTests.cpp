// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillMotionDriver.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Curves/CurveFloat.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

namespace UE::DreamSkill::Tests::Motion
{
	struct FScene
	{
		FTestWorldWrapper World;
		ACharacter* Hero = nullptr;
		UCharacterMovementComponent* Move = nullptr;
		FDreamSkillMotionDriver Driver;
		FDreamSkillActionHandle Handle{FGuid::NewGuid(), FGuid::NewGuid(), TEXT("Step"), 1, 1};
		FDreamSkillMotion Step;

		bool Create(FAutomationTestBase& Test)
		{
			if (!World.CreateTestWorld(EWorldType::Game) || !World.BeginPlayInTestWorld())
			{
				World.ForwardErrorMessages(&Test);
				return false;
			}
			Hero = World.GetTestWorld()->SpawnActor<ACharacter>(FVector(0, 0, 200), FRotator::ZeroRotator);
			if (!Test.TestNotNull(TEXT("Spawn character"), Hero)) { return false; }
			Move = Hero->GetCharacterMovement();
			Move->bRunPhysicsWithNoController = true;
			Move->SetMovementMode(MOVE_Flying);
			Move->BrakingDecelerationFlying = 0.f;
			Step.Source = EDreamSkillMotionSource::RootMotionSource;
			Step.Target = TEXT("Forward");
			Step.EndMs = 320;
			Step.DistanceCm = 320.f;
			return true;
		}

		UBoxComponent* Block(const FVector& Center, const FVector& HalfExtent)
		{
			auto* Owner = World.GetTestWorld()->SpawnActor<AActor>();
			if (!Owner) { return nullptr; }
			auto* Box = NewObject<UBoxComponent>(Owner);
			Owner->SetRootComponent(Box);
			Box->InitBoxExtent(HalfExtent);
			Box->SetWorldLocation(Center);
			Box->SetCollisionObjectType(ECC_WorldStatic);
			Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			Box->SetCollisionResponseToAllChannels(ECR_Block);
			Box->RegisterComponent();
			return Box;
		}

		void Advance(int32 Frames, int32 Rate = 60)
		{
			for (int32 I = 0; I < Frames; ++I)
			{
				Move->TickComponent(1.f / Rate, LEVELTICK_All, &Move->PrimaryComponentTick);
			}
		}

		bool Idle()
		{
			const FVector Stop = Hero->GetActorLocation();
			Advance(12);
			return !Move->CurrentRootMotion.HasActiveRootMotionSources() && Move->Velocity.IsNearlyZero(0.1)
				&& Hero->GetActorLocation().Equals(Stop, 0.1);
		}

		FName Start(const UCurveFloat* Curve = nullptr, int32 ElapsedMs = 0)
		{
			return Driver.Start(*Hero, Handle, Step, FVector::ForwardVector, Curve, ElapsedMs);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskMotionStep, "DreamSkill.Combat.Motion.Step",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskMotionStep::RunTest(const FString& Parameters)
	{
		for (const int32 Rate : { 30, 60, 120, 8 })
		{
			FScene Scene;
			if (!Scene.Create(*this)) { return false; }
			Scene.Step.Curve = TEXT("CV_EvadeEase");
			auto* Curve = NewObject<UCurveFloat>();
			Curve->FloatCurve.AddKey(0.f, 0.f);
			Curve->FloatCurve.AddKey(0.5f, 0.25f);
			Curve->FloatCurve.AddKey(1.f, 1.f);
			TestTrue(TEXT("Reject unresolved curve and missed window"), !Scene.Start().IsNone()
				&& !Scene.Start(Curve, 320).IsNone() && !Scene.Move->CurrentRootMotion.HasActiveRootMotionSources());
			if (!TestTrue(TEXT("Submit Step"), Scene.Start(Curve).IsNone())) { return false; }
			FDreamSkillMotionDriver Rival;
			TestTrue(TEXT("Pending source already owns XY"),
				Rival.Start(*Scene.Hero, Scene.Handle, Scene.Step, FVector::RightVector, Curve) == TEXT("MotionConflict"));
			const FVector Start = Scene.Hero->GetActorLocation();
			const int32 Frames = FMath::CeilToInt(0.32f * Rate);
			for (int32 I = 1; I <= Frames; ++I)
			{
				Scene.Advance(1, Rate);
				const float Phase = FMath::Min(1.f, I / (0.32f * Rate));
				const double Travel = Curve->GetFloatValue(Phase) * 320.0;
				TestTrue(TEXT("CMC integrates cumulative differences"),
					Scene.Hero->GetActorLocation().Equals(Start + FVector(Travel, 0, 0), 0.25));
			}
			const FVector End = Scene.Hero->GetActorLocation();
			AddInfo(FString::Printf(TEXT("Step %d Hz %d frames delta=%s"), Rate, Frames, *(End - Start).ToString()));
			TestTrue(TEXT("Natural expiry includes partial end tick and cleanup"),
				(End - Start).Equals(FVector(320, 0, 0), 0.25) && Scene.Idle());
			TestTrue(TEXT("Release expired handle exactly once"), Scene.Driver.Stop(Scene.Handle) && !Scene.Driver.Stop(Scene.Handle));

			++Scene.Handle.Generation;
			TestTrue(TEXT("Enter at half-time"), Scene.Start(Curve, 160).IsNone());
			Scene.Advance(FMath::CeilToInt(0.16f * Rate), Rate);
			TestTrue(TEXT("Only unconsumed 75% remains"), Scene.Hero->GetActorLocation().Equals(End + FVector(240, 0, 0), 0.25)
				&& Scene.Idle());
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskMotionCollision, "DreamSkill.Combat.Motion.Collision",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskMotionCollision::RunTest(const FString& Parameters)
	{
		{
			FScene Scene;
			if (!Scene.Create(*this)) { return false; }
			auto* Wall = Scene.Block(FVector(210, 0, 200), FVector(10, 400, 400));
			if (!TestTrue(TEXT("Start toward wall"), Wall && Scene.Start().IsNone())) { return false; }
			Scene.Advance(14);
			const double Limit = 200.0 - Scene.Hero->GetCapsuleComponent()->GetScaledCapsuleRadius();
			TestTrue(TEXT("CMC capsule contacts wall before expiry"),
				FMath::Abs(Scene.Hero->GetActorLocation().X - Limit) < 1.0 && Scene.Move->CurrentRootMotion.HasActiveRootMotionSources());
			TestTrue(TEXT("Cancel at contact"), Scene.Driver.Stop(Scene.Handle, true));
			Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			TestTrue(TEXT("Removing wall does not resume movement"), Scene.Idle());
		}
		{
			FScene Scene;
			if (!Scene.Create(*this)) { return false; }
			const double FloorZ = 180.0 - Scene.Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
			auto* Floor = Scene.Block(FVector(0, 0, FloorZ - 10), FVector(1000, 1000, 10));
			Scene.Move->SetMovementMode(MOVE_Falling);
			if (!TestTrue(TEXT("Start over floor"), Floor && Scene.Start().IsNone())) { return false; }
			for (int32 I = 0; I < 18 && Scene.Move->IsFalling(); ++I) { Scene.Advance(1); }
			const FVector Landed = Scene.Hero->GetActorLocation();
			TestTrue(TEXT("XY override permits gravity and landing"), Landed.X > 0 && Landed.Z < 185
				&& Scene.Move->IsMovingOnGround() && Scene.Move->CurrentFloor.IsWalkableFloor());
			TestTrue(TEXT("Interrupt on landing"), Scene.Driver.Stop(Scene.Handle, true) && Scene.Idle());
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskMotionOwnership, "DreamSkill.Combat.Motion.Ownership",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskMotionOwnership::RunTest(const FString& Parameters)
	{
		FScene Scene;
		if (!Scene.Create(*this) || !TestTrue(TEXT("Start dodge"), Scene.Start().IsNone())) { return false; }
		Scene.Advance(6);
		const auto Old = Scene.Handle;
		const FVector Dodge = Scene.Hero->GetActorLocation();
		TestTrue(TEXT("Dodge interruption at 100 ms"), FMath::Abs(Dodge.X - 100.0) < 0.25 && Scene.Driver.Stop(Old, true));
		++Scene.Handle.Generation;
		TestTrue(TEXT("Immediate re-entry ignores stale stop"), Scene.Start().IsNone() && !Scene.Driver.Stop(Old, true));
		Scene.Advance(3);
		const FVector Next = Scene.Hero->GetActorLocation();
		TestTrue(TEXT("Replacement drives CMC"), (Next - Dodge).Equals(FVector(50, 0, 0), 0.25));

		auto External = MakeShared<FRootMotionSource_ConstantForce>();
		External->InstanceName = Scene.Step.Target;
		External->AccumulateMode = ERootMotionAccumulateMode::Override;
		External->Force = FVector(0, 600, 0);
		External->Duration = 0.5f;
		const uint16 Id = Scene.Move->ApplyRootMotionSource(External);
		TestTrue(TEXT("Only our RMS is marked for removal"), Scene.Driver.Stop(Scene.Handle, true)
			&& !Scene.Start().IsNone() && !External->Status.HasFlag(ERootMotionSourceStatusFlags::MarkedForRemoval));
		Scene.Advance(3);
		TestTrue(TEXT("External same-name source still moves independently"), Scene.Move->GetRootMotionSourceByID(Id) == External
			&& (Scene.Hero->GetActorLocation() - Next).Equals(FVector(0, 30, 0), 0.25));
		return !HasAnyErrors();
	}
}
#endif
