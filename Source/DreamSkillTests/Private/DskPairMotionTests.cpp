// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillPairMotion.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillPair.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

namespace UE::DreamSkill::Tests::PairMotion
{
	static FDreamSkillPairSpec Profile()
	{
		FDreamSkillPairSpec Spec;
		Spec.bEnabled = true;
		Spec.DistanceCm = 85;
		Spec.MaxDistanceCm = 220;
		Spec.MaxHeightCm = 60;
		return Spec;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPairVariants, "DreamSkill.Runtime.Pair.Motion.Variants",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FPairVariants::RunTest(const FString& Parameters)
	{
		FDreamSkillPairSpec Spec = Profile();
		FTransform Hero, Partner;
		FName Variant;
		FString Error;
		const FVector Origin(1200, -730, 55);
		const FTransform Receiver(FRotator(0, 90, 0), Origin);
		auto Solve = [&](double Angle, double Distance, double Height)
		{
			const FVector Offset = FRotator(0, 90 + Angle, 0).Vector() * Distance + FVector(0, 0, Height);
			const FTransform Start(FRotator(5, 45, 3), Origin + Offset, FVector(1.1));
			return FDreamSkillPairMotion::Solve(Start, Receiver, Spec, Hero, Partner, Variant, Error);
		};
		for (double Angle : {0., 60., 90., -90., 120., 180.})
		{
			if (!Solve(Angle, 180, 30)) { AddError(Error); return false; }
			const FName Expected = FMath::Abs(Angle) <= 60. ? TEXT("Front") : FMath::Abs(Angle) >= 120. ? TEXT("Back") : TEXT("Side");
			TestEqual(TEXT("Variant relative to receiver"), Variant, Expected);
			TestTrue(TEXT("Receiver fixed, XY separation and original Z"), Partner.GetLocation().Equals(Origin)
				&& FMath::IsNearlyEqual(FVector::Dist2D(Hero.GetLocation(), Origin), 85., .001)
				&& FMath::IsNearlyEqual(Hero.GetLocation().Z, 85.));
			const FVector ToHero = (Hero.GetLocation() - Origin).GetSafeNormal2D();
			TestTrue(TEXT("Only facing and horizontal translation change"), Partner.Rotator().Vector().Equals(ToHero, .001)
				&& Hero.Rotator().Vector().GetSafeNormal2D().Equals(-ToHero, .001)
				&& FMath::IsNearlyEqual(Hero.Rotator().Pitch, 5., .001) && FMath::IsNearlyEqual(Hero.Rotator().Roll, 3., .001)
				&& Hero.GetScale3D().Equals(FVector(1.1)));
		}
		TestFalse(TEXT("Too far"), Solve(0, 221, 0));
		TestFalse(TEXT("Height veto"), Solve(0, 180, -61));
		TestFalse(TEXT("No arbitrary direction at zero XY separation"), Solve(0, 0, 10));
		const auto Mid = FDreamSkillPairMotion::Interpolate(FTransform(FRotator(0, 170, 0)), FTransform(FRotator(0, -170, 0)), .5f);
		TestTrue(TEXT("Shortest yaw across wrap"), FMath::IsNearlyEqual(FMath::Abs(Mid.Rotator().Yaw), 180., .001));
		return !HasAnyErrors();
	}

	struct FPairScene
	{
		FTestWorldWrapper World;
		UCapsuleComponent* Hero = nullptr;
		UCapsuleComponent* Partner = nullptr;
		FDreamSkillPairMotion Motion;
		FDreamSkillPairSpec Spec = Profile();
		FString Error;

		template<class T>
		T* Body(const FVector& At, const FRotator& Facing, ECollisionChannel Channel)
		{
			AActor* Owner = World.GetTestWorld()->SpawnActor<AActor>();
			if (!Owner) { return nullptr; }
			auto* Root = NewObject<T>(Owner);
			Owner->SetRootComponent(Root);
			Root->SetWorldLocationAndRotation(At, Facing);
			Root->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			Root->SetCollisionObjectType(Channel);
			Root->SetCollisionResponseToAllChannels(ECR_Block);
			Root->SetGenerateOverlapEvents(false);
			return Root;
		}

		bool Box(FVector Center, FVector Extent, FRotator Rotation = FRotator::ZeroRotator)
		{
			auto* Wall = Body<UBoxComponent>(Center, Rotation, ECC_WorldStatic);
			if (!Wall) { return false; }
			Wall->InitBoxExtent(Extent);
			Wall->RegisterComponent();
			return Wall->IsPhysicsStateCreated();
		}

		bool Open(float PartnerRadius = 34.f)
		{
			if (!World.CreateTestWorld(EWorldType::Game)) { return false; }
			Hero = Body<UCapsuleComponent>(FVector(0, 0, 90), FRotator(0, 90, 0), ECC_Pawn);
			Partner = Body<UCapsuleComponent>(FVector(180, 0, 90), FRotator(0, 180, 0), ECC_Pawn);
			if (!Hero || !Partner) { return false; }
			Hero->InitCapsuleSize(34, 88);
			Partner->InitCapsuleSize(PartnerRadius, 88);
			Hero->RegisterComponent();
			Partner->RegisterComponent();
			return Hero->IsPhysicsStateCreated() && Partner->IsPhysicsStateCreated();
		}

		bool Prepare() { return Motion.Prepare(Hero->GetOwner(), Partner->GetOwner(), Spec, Error); }
		bool Apply(float Align, float Pull) { return Motion.Apply(Align, Pull, Error); }
		bool At(double X, double OtherX) const
		{
			return Hero->GetComponentLocation().Equals(FVector(X, 0, 90), .01)
				&& Partner->GetComponentLocation().Equals(FVector(OtherX, 0, 90), .01);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPairTravel, "DreamSkill.Runtime.Pair.Motion.Travel",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FPairTravel::RunTest(const FString& Parameters)
	{
		FPairScene Scene;
		if (!TestTrue(TEXT("Real capsules and flat ground"), Scene.Open(45) && Scene.Box({0, 0, -5}, {500, 500, 5}))) { return false; }
		Scene.Spec.DistanceCm = 75;
		Scene.Spec.TravelCm = 60;
		Scene.Hero->IgnoreActorWhenMoving(Scene.Partner->GetOwner(), true);
		const auto Start = Scene.Hero->GetComponentTransform();
		if (!Scene.Prepare()) { AddError(Scene.Error); return false; }
		TestTrue(TEXT("Preparing and sampling zero are inert"), Scene.At(0, 180) && Scene.Apply(0, 0) && Scene.Apply(0, 0)
			&& Scene.Hero->GetComponentTransform().Equals(Start));
		TestTrue(TEXT("Adjust to body width plus clearance"), Scene.Motion.HeroGoal.GetLocation().Equals(FVector(99, 0, 90)));
		TestTrue(TEXT("Reject travel before contact"), !Scene.Apply(.25f, .25f) && Scene.At(0, 180));
		TestTrue(TEXT("Partial alignment, no snap"), Scene.Apply(.5f, 0) && Scene.At(49.5, 180)
			&& Scene.Hero->GetComponentRotation().Equals(FRotator(0, 45, 0), .01));
		TestTrue(TEXT("Skip across contact into synchronized pull"), Scene.Apply(1, .5f) && Scene.At(69, 150));
		TestTrue(TEXT("Both move towards the initiator"), Scene.Apply(1, 1) && Scene.At(39, 120));
		TestTrue(TEXT("Preserve existing movement ignores only"), Scene.Hero->GetMoveIgnoreActors().Contains(Scene.Partner->GetOwner())
			&& !Scene.Partner->GetMoveIgnoreActors().Contains(Scene.Hero->GetOwner()));
		TestTrue(TEXT("Cannot rewind runtime motion"), !Scene.Apply(1, 0) && Scene.At(39, 120));
		Scene.Motion = FDreamSkillPairMotion();
		TestTrue(TEXT("Cleanup retains final world positions"), Scene.At(39, 120));
		Scene.Spec.TravelCm = 0;
		TestTrue(TEXT("No extra displacement for rescue"), Scene.Prepare() && Scene.Apply(1, 1) && Scene.At(39, 120));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPairBarriers, "DreamSkill.Runtime.Pair.Motion.Barriers",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FPairBarriers::RunTest(const FString& Parameters)
	{
		{
			FPairScene Scene;
			if (!Scene.Open() || !Scene.Box({140, 0, 90}, {2, 60, 90})) { return false; }
			TestTrue(TEXT("Wall separating participants"), !Scene.Prepare() && !Scene.Error.IsEmpty() && Scene.At(0, 180));
		}
		{
			FPairScene Scene;
			Scene.Spec.TravelCm = 160;
			if (!Scene.Open() || !Scene.Box({-45, 0, 90}, {3, 40, 80})) { return false; }
			TestTrue(TEXT("Wall behind initiator vetoes pull before alignment"), !Scene.Prepare()
				&& Scene.Error == TEXT("PairPathBlocked") && Scene.At(0, 180));
		}
		{
			FPairScene Scene;
			if (!Scene.Open() || !Scene.Box({0, 0, -16}, {90, 80, 5}, FRotator(12, 0, 0))) { return false; }
			TestTrue(TEXT("Slope cannot be followed with XY authority"), !Scene.Prepare() && Scene.Error == TEXT("PairSlope"));
		}
		{
			FPairScene Scene;
			if (!Scene.Open() || !Scene.Box({0, 0, -5}, {42, 80, 5})) { return false; }
			TestTrue(TEXT("Ledge cannot be crossed"), !Scene.Prepare() && Scene.Error == TEXT("PairGroundChanged"));
		}
		{
			FPairScene Scene;
			Scene.Spec.TravelCm = 60;
			if (!Scene.Open() || !Scene.Prepare() || !Scene.Box({70, 32, 90}, {3, 4, 80})) { return false; }
			TestTrue(TEXT("New obstacle on contact leg blocks even when final position is clear"),
				!Scene.Apply(1, 1) && Scene.Error == TEXT("PairPathBlocked") && Scene.At(0, 180));
		}
		{
			FPairScene Scene;
			Scene.Spec.TravelCm = 60;
			if (!Scene.Open() || !Scene.Prepare() || !Scene.Apply(1, 0) || !Scene.Box({5, 0, 90}, {5, 30, 80})) { return false; }
			TestTrue(TEXT("New barrier stops both at last safe pose"), !Scene.Apply(1, 1) && Scene.At(95, 180));
			Scene.Partner->GetOwner()->Destroy();
			TestTrue(TEXT("Lost participant invalidates motion"), !Scene.Apply(1, 0) && Scene.Error == TEXT("PairBodyChanged"));
		}
		{
			FPairScene Scene;
			if (!Scene.Open(78)) { return false; }
			TestTrue(TEXT("Reject unbounded body-size correction"), !Scene.Prepare() && Scene.Error == TEXT("PairBodySize"));
		}
		return !HasAnyErrors();
	}
}
#endif
