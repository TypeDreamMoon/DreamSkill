// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCollision.h"
#include "DreamSkillProfiler.h"

#include "CollisionShape.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/HitResult.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

namespace UE::DreamSkill::Collision
{
	struct FWorldQuery
	{
		const UWorld& World;
		const FCollisionObjectQueryParams& Objects;
		FCollisionQueryParams Params;
		TArray<FDreamSkillContact>& Out;
		TMap<AActor*, int32> Indices;
		TArray<FHitResult> Hits;

		void Record(AActor* Actor, const FVector& Point, double Fraction)
		{
			if (!IsValid(Actor)) { return; }
			int32& Index = Indices.FindOrAdd(Actor, INDEX_NONE);
			if (Index == INDEX_NONE) { Index = Out.AddDefaulted(); }
			else if (Out[Index].Fraction <= Fraction) { return; }
			Out[Index] = {Actor, Point, Fraction};
		}

		void Overlap(const FVector& Center, const FQuat& Rotation, const FCollisionShape& Shape, double Fraction)
		{
			TArray<FOverlapResult> Overlaps;
			World.OverlapMultiByObjectType(Overlaps, Center, Rotation, Objects, Shape, Params);
			for (const FOverlapResult& Result : Overlaps)
			{
				FVector Point;
				UPrimitiveComponent* Component = Result.GetComponent();
				if (!Component || Component->GetClosestPointOnCollision(Center, Point) <= 0.f)
				{
					Point = Center;
				}
				Record(Result.GetActor(), Point, Fraction);
			}
		}

		void Sweep(const FVector& Start, const FVector& End, const FQuat& Rotation, const FCollisionShape& Shape, bool bClosing)
		{
			if (Start.Equals(End, UE_SMALL_NUMBER))
			{
				Overlap(Start, Rotation, Shape, 0.);
				return;
			}

			Hits.Reset();
			World.SweepMultiByObjectType(Hits, Start, End, Rotation, Objects, Shape, Params);
			for (const FHitResult& Result : Hits)
			{
				if (bClosing && Result.Time >= 1.f) { continue; }
				Record(Result.GetActor(), Result.ImpactPoint, Result.Time);
			}
		}

		bool Blade(const FDreamSkillHitPose& Current, const FDreamSkillHitPose* Previous,
			float Radius, bool bClosing, FString& Error)
		{
			const FVector Span = Current.To - Current.From;
			const double Length = Span.Size();
			const FVector OldSpan = Previous ? Previous->To - Previous->From : Span;
			const double MaxLength = FMath::Max(Length, OldSpan.Size());
			if (Current.From.ContainsNaN() || Current.To.ContainsNaN()
				|| (Previous && (Previous->From.ContainsNaN() || Previous->To.ContainsNaN()))
				|| !FMath::IsFinite(MaxLength) || MaxLength * 0.5 + Radius > MAX_flt)
			{
				Error = TEXT("Invalid SocketSweep endpoints.");
				return false;
			}

			const FCollisionShape Sphere = FCollisionShape::MakeSphere(Radius);
			const bool bPoint = Length <= UE_KINDA_SMALL_NUMBER;
			const FCollisionShape BladeShape = bPoint ? Sphere
				: FCollisionShape::MakeCapsule(Radius, static_cast<float>(Length * 0.5 + Radius));
			const FQuat Rotation = bPoint ? FQuat::Identity : FQuat::FindBetweenNormals(FVector::UpVector, Span / Length);
			const FVector Center = Current.From + Span * 0.5;
			if (!Previous)
			{
				Overlap(Center, Rotation, BladeShape, 1.);
				return true;
			}
			if (Span.Equals(OldSpan, UE_SMALL_NUMBER))
			{
				Sweep(Previous->From + OldSpan * 0.5, Center, Rotation, BladeShape, bClosing);
				return true;
			}

			// A UE sweep has a single orientation. Track corresponding points on a rotating
			// or extending blade instead, including both sockets. Reject unbounded query costs.
			constexpr int32 MaxSegments = 256;
			const double Required = MaxLength / Radius;
			if (Required > MaxSegments)
			{
				Error = TEXT("Rotating SocketSweep exceeds 256 blade segments.");
				return false;
			}
			const int32 Segments = FMath::Max(1, FMath::CeilToInt(Required));
			for (int32 Index = 0; Index <= Segments; ++Index)
			{
				const double Alpha = static_cast<double>(Index) / Segments;
				Sweep(FMath::Lerp(Previous->From, Previous->To, Alpha),
					FMath::Lerp(Current.From, Current.To, Alpha), FQuat::Identity, Sphere, bClosing);
			}
			if (!bClosing) { Overlap(Center, Rotation, BladeShape, 1.); }
			return true;
		}
	};
}

bool FDreamSkillCollision::Query(AActor* Caster, const FDreamSkillHitDefinition& Hit, const FDreamSkillHitPose& Current,
	const FDreamSkillHitPose* Previous, bool bClosing, const FCollisionObjectQueryParams& Objects,
	TArray<FDreamSkillContact>& Out, FString& Error)
{
	DSK_PROFILE_NAMED(Collision, Hit.Id);
	using EShape = EDreamSkillHitShape;
	Out.Reset();
	Error.Reset();
	const UWorld* World = IsValid(Caster) ? Caster->GetWorld() : nullptr;
	if (!World || !World->GetPhysicsScene() || !Objects.IsValid())
	{
		Error = TEXT("Collision needs a valid caster, physics world and object mask.");
		return false;
	}
	if (bClosing && (Hit.Shape != EShape::SocketSweep || !Previous))
	{
		Error = TEXT("Closing a SocketSweep requires a previous sample.");
		return false;
	}

	UE::DreamSkill::Collision::FWorldQuery QueryWorld{
		*World, Objects, FCollisionQueryParams(SCENE_QUERY_STAT(DreamSkillCollision), false, Caster), Out, {}, {}};
	const bool bRadius = FMath::IsFinite(Hit.RadiusCm) && Hit.RadiusCm > FCollisionShape::MinSphereRadius();
	if (Hit.Shape == EShape::SocketSweep && bRadius)
	{
		if (!QueryWorld.Blade(Current, Previous, Hit.RadiusCm, bClosing, Error)) { return false; }
	}
	else
	{
		FCollisionShape Shape;
		if (Hit.Shape == EShape::Sphere && bRadius)
		{
			Shape = FCollisionShape::MakeSphere(Hit.RadiusCm);
		}
		else if (Hit.Shape == EShape::Box && !Hit.HalfExtentCm.ContainsNaN()
			&& Hit.HalfExtentCm.GetMin() > FCollisionShape::MinBoxExtent() && Hit.HalfExtentCm.GetMax() <= MAX_flt)
		{
			Shape = FCollisionShape::MakeBox(Hit.HalfExtentCm);
		}
		else if (Hit.Shape == EShape::Capsule && bRadius && FMath::IsFinite(Hit.HalfHeightCm) && Hit.HalfHeightCm >= Hit.RadiusCm)
		{
			Shape = FCollisionShape::MakeCapsule(Hit.RadiusCm, Hit.HalfHeightCm);
		}
		if (Shape.IsLine() || !Current.Origin.IsValid())
		{
			Error = TEXT("Invalid skill collision dimensions or world pose.");
			return false;
		}
		QueryWorld.Overlap(Current.Origin.GetLocation(), Current.Origin.GetRotation(), Shape, 1.);
	}

	Out.Sort([](const FDreamSkillContact& A, const FDreamSkillContact& B)
	{
		if (A.Fraction != B.Fraction) { return A.Fraction < B.Fraction; }
		return A.Target->GetPathName() < B.Target->GetPathName();
	});
	return true;
}
