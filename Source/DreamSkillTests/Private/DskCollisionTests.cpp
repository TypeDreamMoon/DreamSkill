// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCollision.h"

#include "Components/SphereComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Collision
{
	struct FFixture
	{
		FTestWorldWrapper World;
		AActor* Caster = nullptr;
		FDreamSkillHitDefinition Hit;
		FDreamSkillHitPose Pose;
		TArray<FDreamSkillContact> Contacts;
		FString Error;

		AActor* Body(FVector Center, AActor* Owner = nullptr, ECollisionChannel Channel = ECC_Pawn)
		{
			if (!Owner) { Owner = World.GetTestWorld()->SpawnActor<AActor>(); }
			if (!Owner) { return nullptr; }
			USphereComponent* Sphere = NewObject<USphereComponent>(Owner);
			if (Owner->GetRootComponent()) { Sphere->SetupAttachment(Owner->GetRootComponent()); }
			else { Owner->SetRootComponent(Sphere); }
			Sphere->InitSphereRadius(2.f);
			Sphere->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			Sphere->SetCollisionObjectType(Channel);
			Sphere->SetCollisionResponseToAllChannels(ECR_Block);
			Sphere->SetGenerateOverlapEvents(false);
			Sphere->RegisterComponent();
			Sphere->SetWorldLocation(Center);
			return Sphere->IsPhysicsStateCreated() ? Owner : nullptr;
		}

		bool Open(FAutomationTestBase& Test)
		{
			if (!Test.TestTrue(TEXT("Create collision world"), World.CreateTestWorld(EWorldType::Game))) { return false; }
			Caster = Body(FVector::ZeroVector);
			return Test.TestNotNull(TEXT("Caster has query collision"), Caster);
		}

		bool Query(const FDreamSkillHitPose* Previous = nullptr, bool bClosing = false)
		{
			return FDreamSkillCollision::Query(Caster, Hit, Pose, Previous, bClosing,
				FCollisionObjectQueryParams(ECC_Pawn), Contacts, Error);
		}

		bool Only(AActor* Target) const
		{
			return Target && Contacts.Num() == 1 && Contacts[0].Target.Get() == Target && Contacts[0].Fraction == 1.;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskCollisionShapes, "DreamSkill.Combat.Collision.WorldShapes",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskCollisionShapes::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		AActor* X = F.Body(FVector(8, 0, 0));
		AActor* Y = F.Body(FVector(0, 14, 0));
		AActor* FarX = F.Body(FVector(24, 0, 0));
		if (!TestTrue(TEXT("Register duplicate body, wrong object type and capsule near miss"),
			X && Y && FarX && F.Body(FVector(9, 0, 0), X)
			&& F.Body(FVector(0, 0, 1), nullptr, ECC_WorldDynamic) && F.Body(FVector(28, 0, 0)))) { return false; }

		F.Hit.Shape = EDreamSkillHitShape::Sphere;
		F.Hit.RadiusCm = 10.f;
		TestTrue(TEXT("Object mask and caster exclusion, two components merge"), F.Query() && F.Only(X));

		F.Hit.Shape = EDreamSkillHitShape::Box;
		F.Hit.HalfExtentCm = FVector(16, 3, 3);
		F.Pose.Origin = FTransform(FRotator(0, 90, 0), FVector::ZeroVector, FVector(4));
		TestTrue(TEXT("Oriented box uses world half-extents independent of socket scale"), F.Query() && F.Only(Y));

		F.Hit.Shape = EDreamSkillHitShape::Capsule;
		F.Hit.RadiusCm = 4.f;
		F.Hit.HalfHeightCm = 25.f;
		F.Pose.Origin = FTransform(FQuat::FindBetweenNormals(FVector::UpVector, FVector::ForwardVector));
		TestTrue(TEXT("Capsule rotates local Z and half-height includes caps"), F.Query() && F.Contacts.Num() == 2
			&& F.Contacts.ContainsByPredicate([FarX](const FDreamSkillContact& C) { return C.Target.Get() == FarX; })
			&& F.Contacts.ContainsByPredicate([X](const FDreamSkillContact& C) { return C.Target.Get() == X; }));
		F.Hit.HalfHeightCm = 3.f;
		TestTrue(TEXT("Reject invalid capsule and clear stale contacts"), !F.Query() && F.Contacts.IsEmpty() && !F.Error.IsEmpty());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskCollisionTranslation, "DreamSkill.Combat.Collision.BladeTranslation",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskCollisionTranslation::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		F.Hit.Shape = EDreamSkillHitShape::SocketSweep;
		F.Hit.RadiusCm = 4.f;
		F.Pose.From = FVector(-30, 0, 0);
		F.Pose.To = FVector(30, 0, 0);
		AActor* Initial = F.Body(FVector::ZeroVector);
		AActor* Late = F.Body(FVector(0, 90, 0));
		AActor* Early = F.Body(FVector(0, 70, 0));
		if (!TestTrue(TEXT("Place two bodies on one moving path"), Initial && Late && Early
			&& F.Body(FVector(0, 30, 0), Early))) { return false; }
		TestTrue(TEXT("First sample covers the full span between sockets"), F.Query() && F.Only(Initial));
		const FDreamSkillHitPose Start = F.Pose;
		F.Pose.From.Y = F.Pose.To.Y = 100.;
		TestTrue(TEXT("Blade interior crosses targets missed by both endpoints"), F.Query(&Start, true)
			&& F.Contacts.Num() == 3 && F.Contacts[0].Target.Get() == Initial && F.Contacts[0].Fraction == 0.
			&& F.Contacts[1].Target.Get() == Early && FMath::IsNearlyEqual(F.Contacts[1].Fraction, 0.24, 0.001)
			&& F.Contacts[2].Target.Get() == Late && FMath::IsNearlyEqual(F.Contacts[2].Fraction, 0.84, 0.001));
		TestTrue(TEXT("No closing sample without history"), !F.Query(nullptr, true) && !F.Error.IsEmpty());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskCollisionRotation, "DreamSkill.Combat.Collision.BladeClosing",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskCollisionRotation::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		F.Hit.Shape = EDreamSkillHitShape::SocketSweep;
		F.Hit.RadiusCm = 4.f;
		FDreamSkillHitPose Start;
		Start.To = FVector(80, 0, 0);
		F.Pose.From = FVector(0, 100, 0);
		F.Pose.To = FVector(40, 80, 0);
		AActor* Base = F.Body(FVector(0, 105, 0));
		AActor* Middle = F.Body(FVector(26, 63, 0));
		// Offset outside the next spoke's reach, so only the tip can contact this target.
		AActor* Tip = F.Body(FVector(65, 42, 0));
		AActor* AtClose = F.Body(FVector(0, 106, 0));
		if (!TestTrue(TEXT("Place blade targets"), Base && Middle && Tip && AtClose)) { return false; }

		TestTrue(TEXT("Tail includes both sockets and the rotating interior, excluding exact end contact"),
			F.Query(&Start, true) && F.Contacts.Num() == 3
			&& F.Contacts[0].Target.Get() == Tip && FMath::IsNearlyEqual(F.Contacts[0].Fraction, 0.465, 0.001)
			&& F.Contacts[1].Target.Get() == Middle
			&& F.Contacts[2].Target.Get() == Base && FMath::IsNearlyEqual(F.Contacts[2].Fraction, 0.99, 0.001));
		const FDreamSkillHitPose Next = F.Pose;
		F.Pose.From.Y += 20.;
		F.Pose.To.Y += 20.;
		TestTrue(TEXT("Following sweep admits the boundary target"), F.Query(&Next)
			&& F.Contacts.ContainsByPredicate([AtClose](const FDreamSkillContact& C) { return C.Target.Get() == AtClose; }));
		F.Hit.RadiusCm = 0.01f;
		TestTrue(TEXT("Unbounded angular sampling fails explicitly"), !F.Query(&Start) && !F.Error.IsEmpty() && F.Contacts.IsEmpty());
		return !HasAnyErrors();
	}
}
#endif
