// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillPairMotion.h"
#include "DreamSkillPair.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/CapsuleComponent.h"
#include "Engine/HitResult.h"
#include "Engine/ScopedMovementUpdate.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::PairMotion
{
	static bool Fail(FString& Error, const TCHAR* Reason)
	{
		Error = Reason;
		return false;
	}

	static UCapsuleComponent* Root(AActor* Actor)
	{
		if (!IsValid(Actor) || Actor->IsActorBeingDestroyed() || !Actor->HasAuthority()) { return nullptr; }
		auto* Body = Cast<UCapsuleComponent>(Actor->GetRootComponent());
		if (!IsValid(Body) || !Body->IsRegistered() || !Body->IsPhysicsStateCreated() || Body->Mobility != EComponentMobility::Movable ||
			Body->GetAttachParent() || Body->IsSimulatingPhysics() || !Body->IsQueryCollisionEnabled() ||
			Body->GetCollisionResponseToChannel(ECC_WorldStatic) != ECR_Block ||
			!Body->GetUpVector().Equals(FVector::UpVector, 1.e-4)) { return nullptr; }
		return Body;
	}

	/** One participant's movement channel, testing the scene without either reserved body. */
	struct FRoute
	{
		const UWorld& World;
		const ECollisionChannel Channel;
		const FCollisionResponseParams Responses;
		FCollisionQueryParams Params;
		const float HalfHeight;
		const FCollisionShape Shape;

		FRoute(const UCapsuleComponent& Body, const UCapsuleComponent& Other)
			: World(*Body.GetWorld()), Channel(Body.GetCollisionObjectType()),
			Responses(Body.GetCollisionResponseToChannels()), Params(SCENE_QUERY_STAT(DreamSkillPair), false, Body.GetOwner()),
			HalfHeight(Body.GetScaledCapsuleHalfHeight()),
			Shape(FCollisionShape::MakeCapsule(Body.GetScaledCapsuleRadius(), FMath::Max(Body.GetScaledCapsuleRadius(), HalfHeight - .25f)))
		{
			Params.AddIgnoredActor(Other.GetOwner());
		}

		bool ClearBetween(const FVector& A, const FVector& B) const
		{
			return !World.LineTraceTestByChannel(A, B, Channel, Params, Responses);
		}

		bool Ground(FVector At, TOptional<double>& Out, FString& Error) const
		{
			Out.Reset();
			At.Z -= HalfHeight;
			FHitResult Hit;
			if (World.LineTraceSingleByChannel(Hit, At + FVector(0, 0, 15), At - FVector(0, 0, 50), Channel, Params, Responses))
			{
				// This driver owns no vertical axis. Sloped ground needs a different movement solver.
				if (Hit.bStartPenetrating || Hit.ImpactNormal.Z < .996) { return Fail(Error, TEXT("PairSlope")); }
				Out = Hit.ImpactPoint.Z;
			}
			return true;
		}

		bool Check(FVector From, FVector To, TOptional<double> Floor, FString& Error) const
		{
			const double Length = FVector::Dist(From, To);
			if (!FMath::IsFinite(Length) || Length > 2560.) { return Fail(Error, TEXT("PairPathTooLong")); }
			if (World.OverlapBlockingTestByChannel(From, FQuat::Identity, Channel, Shape, Params, Responses) ||
				World.OverlapBlockingTestByChannel(To, FQuat::Identity, Channel, Shape, Params, Responses) ||
				(Length > UE_KINDA_SMALL_NUMBER && World.SweepTestByChannel(From, To, FQuat::Identity, Channel, Shape, Params, Responses)))
			{
				return Fail(Error, TEXT("PairPathBlocked"));
			}
			// Flat-ground and airborne pairs are both supported. Never silently change support.
			const int32 Steps = FMath::Max(1, FMath::CeilToInt(Length / 10.));
			for (int32 I = 0; I <= Steps; ++I)
			{
				TOptional<double> Height;
				if (!Ground(FMath::Lerp(From, To, double(I) / Steps), Height, Error)) { return false; }
				if (Height.IsSet() != Floor.IsSet() || (Height && FMath::Abs(*Height - *Floor) > 2.5))
				{
					return Fail(Error, TEXT("PairGroundChanged"));
				}
			}
			return true;
		}
	};

	static bool Move(UCapsuleComponent& Body, const FTransform& Goal)
	{
		if (Body.GetComponentTransform().Equals(Goal, 1.e-6)) { return true; }
		FHitResult Hit;
		Body.MoveComponent(Goal.GetLocation() - Body.GetComponentLocation(), Goal.GetRotation(), true, &Hit);
		return !Hit.bBlockingHit && Body.GetComponentTransform().Equals(Goal, .001);
	}
}

bool FDreamSkillPairMotion::Solve(const FTransform& Hero, const FTransform& Partner, const FDreamSkillPairSpec& Spec,
	FTransform& OutHero, FTransform& OutPartner, FName& OutVariant, FString& Error)
{
	using namespace UE::DreamSkill::PairMotion;
	Error.Reset();
	OutVariant = NAME_None;
	if (!Hero.IsValid() || !Partner.IsValid() || !FMath::IsFinite(Spec.DistanceCm) || Spec.DistanceCm <= 0.f ||
		!FMath::IsFinite(Spec.MaxDistanceCm) || Spec.MaxDistanceCm < Spec.DistanceCm ||
		!FMath::IsFinite(Spec.MaxHeightCm) || Spec.MaxHeightCm < 0.f ||
		!FMath::IsFinite(Spec.TravelCm) || Spec.TravelCm < 0.f) { return Fail(Error, TEXT("PairInvalidGeometry")); }
	const FVector Delta = Hero.GetLocation() - Partner.GetLocation();
	if (FMath::Abs(Delta.Z) > Spec.MaxHeightCm) { return Fail(Error, TEXT("PairHeight")); }
	if (Delta.Size2D() > Spec.MaxDistanceCm) { return Fail(Error, TEXT("PairDistance")); }
	const FVector Axis = Delta.GetSafeNormal2D();
	if (Axis.IsNearlyZero()) { return Fail(Error, TEXT("PairCoincident")); }
	FRotator FacingA = Hero.Rotator(), FacingB = Partner.Rotator();
	const double Dot = FVector::DotProduct(FRotator(0., FacingB.Yaw, 0.).Vector(), Axis);
	OutVariant = Dot >= .5 - 1.e-8 ? TEXT("Front") : Dot <= -.5 + 1.e-8 ? TEXT("Back") : TEXT("Side");
	FacingA.Yaw = (-Axis).Rotation().Yaw;
	FacingB.Yaw = Axis.Rotation().Yaw;
	FVector Position = Partner.GetLocation() + Axis * Spec.DistanceCm;
	Position.Z = Hero.GetLocation().Z;
	OutHero = FTransform(FacingA, Position, Hero.GetScale3D());
	OutPartner = FTransform(FacingB, Partner.GetLocation(), Partner.GetScale3D());
	return true;
}

FVector FDreamSkillPairMotion::Travel(const FTransform& ContactHero, const FTransform& ContactPartner, const FDreamSkillPairSpec& Spec)
{
	return (ContactHero.GetLocation() - ContactPartner.GetLocation()).GetSafeNormal2D() * Spec.TravelCm;
}

FTransform FDreamSkillPairMotion::Interpolate(const FTransform& Start, const FTransform& Contact, float Alpha)
{
	if (Alpha <= 0.f) { return Start; }
	if (Alpha >= 1.f) { return Contact; }
	FRotator Facing = Start.Rotator();
	Facing.Yaw += FMath::FindDeltaAngleDegrees(Facing.Yaw, Contact.Rotator().Yaw) * Alpha;
	return FTransform(Facing, FMath::Lerp(Start.GetLocation(), Contact.GetLocation(), Alpha), Start.GetScale3D());
}

bool FDreamSkillPairMotion::Prepare(AActor* Hero, AActor* Partner, const FDreamSkillPairSpec& Spec, FString& Error)
{
	using namespace UE::DreamSkill::PairMotion;
	if (bApplying) { return Fail(Error, TEXT("PairMotionBusy")); }
	*this = FDreamSkillPairMotion();
	auto* A = Root(Hero);
	auto* B = Root(Partner);
	if (!Spec.bEnabled || !A || !B || A == B) { return Fail(Error, TEXT("PairNeedsCapsules")); }
	if (!FMath::IsFinite(Spec.DistanceCm) || Spec.DistanceCm <= 0.f) { return Fail(Error, TEXT("PairInvalidGeometry")); }
	const UWorld* World = A->GetWorld();
	if (!World || World != B->GetWorld() || !World->GetPhysicsScene() || World->bIsTearingDown ||
		World->GetNetMode() == NM_Client) { return Fail(Error, TEXT("PairInvalidWorld")); }
	auto Init = [](FBody& Body, UCapsuleComponent* Capsule)
	{
		Body.Capsule = Capsule;
		Body.Start = Body.Last = Capsule->GetComponentTransform();
		Capsule->GetScaledCapsuleSize(Body.Radius, Body.HalfHeight);
		return Body.Radius > 0.f && Body.HalfHeight >= Body.Radius && FMath::IsFinite(Body.HalfHeight);
	};
	if (!Init(Initiator, A) || !Init(Receiver, B)) { return Fail(Error, TEXT("PairInvalidCapsule")); }
	const float Width = Initiator.Radius + Receiver.Radius;
	if (FVector::Dist2D(Initiator.Start.GetLocation(), Receiver.Start.GetLocation()) < Width)
	{
		return Fail(Error, TEXT("PairBodiesOverlap"));
	}
	FDreamSkillPairSpec Adjusted = Spec;
	Adjusted.DistanceCm = FMath::Max(Spec.DistanceCm, Width + 2.f);
	if (Adjusted.DistanceCm > Spec.DistanceCm + 20.f || Adjusted.DistanceCm > Spec.MaxDistanceCm)
	{
		return Fail(Error, TEXT("PairBodySize"));
	}
	if (!Solve(Initiator.Start, Receiver.Start, Adjusted, HeroGoal, PartnerGoal, Variant, Error)) { return false; }
	TravelOffset = Travel(HeroGoal, PartnerGoal, Spec);
	const FRoute HeroPath(*A, *B), PartnerPath(*B, *A);
	const FVector StartA = Initiator.Start.GetLocation(), StartB = Receiver.Start.GetLocation();
	const FVector EndA = HeroGoal.GetLocation(), EndB = PartnerGoal.GetLocation();
	if (!HeroPath.Ground(StartA, Initiator.GroundZ, Error) || !PartnerPath.Ground(StartB, Receiver.GroundZ, Error)) { return false; }
	if (!HeroPath.ClearBetween(StartA, StartB) || !PartnerPath.ClearBetween(EndB, EndA))
	{
		return Fail(Error, TEXT("PairSeparated"));
	}
	if (!HeroPath.Check(StartA, EndA, Initiator.GroundZ, Error) || !PartnerPath.Check(StartB, EndB, Receiver.GroundZ, Error)) { return false; }
	if (!TravelOffset.IsZero() && (!HeroPath.Check(EndA, EndA + TravelOffset, Initiator.GroundZ, Error) ||
		!PartnerPath.Check(EndB, EndB + TravelOffset, Receiver.GroundZ, Error))) { return false; }
	bReady = true;
	return true;
}

bool FDreamSkillPairMotion::Apply(float AlignAlpha, float TravelAlpha, FString& Error)
{
	using namespace UE::DreamSkill::PairMotion;
	Error.Reset();
	if (bApplying || !bReady) { return Fail(Error, TEXT("PairMotionNotReady")); }
	if (!(AlignAlpha >= Aligned && AlignAlpha <= 1.f && TravelAlpha >= Traveled && TravelAlpha <= 1.f) ||
		(!TravelOffset.IsZero() && TravelAlpha > 0.f && AlignAlpha < 1.f)) { return Fail(Error, TEXT("PairMotionClock")); }
	TGuardValue<bool> Guard(bApplying, true);
	auto* A = Initiator.Capsule.Get();
	auto* B = Receiver.Capsule.Get();
	auto Current = [](const FBody& Body, UCapsuleComponent* Capsule)
	{
		return Capsule && Root(Capsule->GetOwner()) == Capsule && Capsule->GetComponentTransform().Equals(Body.Last, .001) &&
			Capsule->GetScaledCapsuleRadius() == Body.Radius && Capsule->GetScaledCapsuleHalfHeight() == Body.HalfHeight;
	};
	if (!Current(Initiator, A) || !Current(Receiver, B)) { return Fail(Error, TEXT("PairBodyChanged")); }
	const UWorld* World = A->GetWorld();
	if (!World || World != B->GetWorld() || !World->GetPhysicsScene() || World->bIsTearingDown ||
		World->GetNetMode() == NM_Client) { return Fail(Error, TEXT("PairInvalidWorld")); }
	const FRoute HeroPath(*A, *B), PartnerPath(*B, *A);
	const FVector Offset = TravelOffset * TravelAlpha;
	FTransform NextA = Interpolate(Initiator.Start, HeroGoal, AlignAlpha);
	FTransform NextB = Interpolate(Receiver.Start, PartnerGoal, AlignAlpha);
	NextA.AddToTranslation(Offset);
	NextB.AddToTranslation(Offset);
	// A long frame may span both moves. The straight shortcut would skip the contact position.
	const bool bCrossContact = Aligned < 1.f && !Offset.IsZero();
	auto Path = [&](const FRoute& Route, const FBody& Body, const FTransform& Contact, const FTransform& Next)
	{
		const FVector From = Body.Last.GetLocation();
		if (bCrossContact && !Route.Check(From, Contact.GetLocation(), Body.GroundZ, Error)) { return false; }
		return Route.Check(bCrossContact ? Contact.GetLocation() : From, Next.GetLocation(), Body.GroundZ, Error);
	};
	if (!Path(HeroPath, Initiator, HeroGoal, NextA) || !Path(PartnerPath, Receiver, PartnerGoal, NextB)) { return false; }
	if (!HeroPath.ClearBetween(NextA.GetLocation(), NextB.GetLocation())) { return Fail(Error, TEXT("PairSeparated")); }
	if (AlignAlpha == Aligned && TravelAlpha == Traveled) { return true; }
	{
		FScopedMovementUpdate MoveA(A), MoveB(B);
		// A deferred update leaves the other capsule's old transform in the physics scene. Our
		// parallel paths maintain clearance. Preserve any pre-existing pair ignore settings.
		const bool bAddA = !A->GetMoveIgnoreActors().Contains(B->GetOwner());
		const bool bAddB = !B->GetMoveIgnoreActors().Contains(A->GetOwner());
		if (bAddA) { A->IgnoreActorWhenMoving(B->GetOwner(), true); }
		if (bAddB) { B->IgnoreActorWhenMoving(A->GetOwner(), true); }
		ON_SCOPE_EXIT
		{
			if (bAddA) { A->IgnoreActorWhenMoving(B->GetOwner(), false); }
			if (bAddB) { B->IgnoreActorWhenMoving(A->GetOwner(), false); }
		};
		if ((bCrossContact && (!Move(*A, HeroGoal) || !Move(*B, PartnerGoal))) || !Move(*A, NextA) || !Move(*B, NextB))
		{
			MoveB.RevertMove();
			MoveA.RevertMove();
			return Fail(Error, TEXT("PairMoveBlocked"));
		}
	}
	Initiator.Last = NextA;
	Receiver.Last = NextB;
	// Overlap callbacks can run as the scopes close. Do not let a lost or displaced participant
	// progress to a gameplay marker on this same clock sample.
	if (!Current(Initiator, Initiator.Capsule.Get()) || !Current(Receiver, Receiver.Capsule.Get()))
	{
		bReady = false;
		return Fail(Error, TEXT("PairBodyChanged"));
	}
	Aligned = AlignAlpha;
	Traveled = TravelAlpha;
	return true;
}
