// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillProjectile.h"
#include "DreamSkillProfiler.h"
#include <limits>

#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"

ADreamSkillProjectileActor::ADreamSkillProjectileActor()
{
	PrimaryActorTick.bCanEverTick = true;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("FlightRoot")));
}

ADreamSkillProjectileActor* ADreamSkillProjectileActor::Spawn(const FDreamSkillProjectileLaunch& Launch)
{
	AActor* Caster = Launch.Caster.Get();
	UWorld* World = Caster ? Caster->GetWorld() : nullptr;
	const auto& Handle = Launch.Handle;
	const auto& Def = Launch.Definition;
	if (!World || World->bIsTearingDown || Launch.SkillId.IsNone() || Def.Id.IsNone()
		|| !Handle.Owner.IsValid() || !Handle.ExecutionId.IsValid() || Handle.ActionId.IsNone()
		|| Handle.Generation == 0 || Handle.Version <= 0
		|| !FMath::IsFinite(Def.SpeedCmPerSecond) || Def.SpeedCmPerSecond <= 0.f || Def.LifetimeMs <= 0
		|| !FMath::IsFinite(Launch.Power) || !FMath::IsFinite(Launch.RadiusCm) || Launch.RadiusCm <= 0.f
		|| Launch.Origin.ContainsNaN() || Launch.Direction.ContainsNaN()
		|| (!Def.Policy.IsNone() && Def.Policy != TEXT("FirstTarget") && Def.Policy != TEXT("OncePerTarget"))
		|| (!Launch.Target.IsExplicitlyNull() && (!Launch.Target.IsValid() || Launch.Target->GetWorld() != World)))
	{
		return nullptr;
	}
	for (const auto& Value : Launch.Snapshot)
	{
		if (Value.Key.IsNone() || !FMath::IsFinite(Value.Value)) { return nullptr; }
	}
	const FVector Direction = Launch.Direction.GetSafeNormal();
	if (!Direction.IsNormalized()) { return nullptr; }

	// Get() alone would treat an incompatible explicitly assigned UClass as an absent override.
	auto Override = Launch.Class;
	UClass* ProjectileClass = Override.GetGCPtr() ? Override.Get() : StaticClass();
	if (!IsValid(ProjectileClass) || ProjectileClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated)) { return nullptr; }

	const FTransform Transform(Direction.Rotation(), Launch.Origin);
	APawn* InstigatorPawn = Cast<APawn>(Caster);
	auto* Actor = World->SpawnActorDeferred<ADreamSkillProjectileActor>(ProjectileClass, Transform, Caster,
		InstigatorPawn ? InstigatorPawn : Caster->GetInstigator(), ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Actor) { return nullptr; }
	Actor->Shot = Launch;
	Actor->Shot.Direction = Direction;
	Actor->bFinished = false;
	Actor->FinishSpawning(Transform);
	if (!IsValid(Actor) || Actor->bFinished) { return nullptr; }
	Actor->SetActorTickEnabled(Launch.bAutoAdvance);
	return Actor;
}

void ADreamSkillProjectileActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Shot.bAutoAdvance || bFinished) { return; }
	// Newly spawned actors may receive a full tick later in the launch frame.
	// Its post-launch portion was swept after the owner installed its listeners.
	if (BirthWorldSeconds >= 0. && GetWorld()->GetTimeSeconds() == BirthWorldSeconds) { return; }
	BirthWorldSeconds = -1.;
	Fly(DeltaSeconds);
}

void ADreamSkillProjectileActor::StartAutoFlight(double ElapsedSeconds)
{
	if (!Shot.bAutoAdvance || bFinished || BirthWorldSeconds >= 0.) { return; }
	BirthWorldSeconds = GetWorld()->GetTimeSeconds();
	if (ElapsedSeconds > 0.) { Fly(ElapsedSeconds); }
}

void ADreamSkillProjectileActor::AdvanceFlight(double DeltaSeconds)
{
	if (!Shot.bAutoAdvance) { Fly(DeltaSeconds); }
}

void ADreamSkillProjectileActor::Fly(double DeltaSeconds)
{
	if (bFinished || bAdvancing || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0) { return; }
	DSK_PROFILE_NAMED(Projectile, Shot.Definition.Id);
	TGuardValue<bool> Guard(bAdvancing, true);
	if (!Shot.Target.IsExplicitlyNull() && !Shot.Target.IsValid())
	{
		FinishFlight(EDreamSkillProjectileEnd::TargetLost);
		return;
	}

	const double Lifetime = Shot.Definition.LifetimeMs / 1000.0;
	// Repeated 1/60 or 1/144 deltas can land just short of an exact lifetime.
	// Retain the rounding residual and snap only within the precision of the input clock.
	const double Delta = DeltaSeconds - AgeResidual;
	const double Sum = AgeSeconds + Delta;
	AgeResidual = (Sum - AgeSeconds) - Delta;
	const double Epsilon = Shot.bAutoAdvance ? FMath::Min(1.e-6, Lifetime * std::numeric_limits<float>::epsilon())
		: Lifetime * std::numeric_limits<double>::epsilon();
	AgeSeconds = Sum >= Lifetime - Epsilon ? Lifetime : Sum;
	const FVector Start = GetActorLocation();
	const FVector End = Shot.Origin + Shot.Direction * (Shot.Definition.SpeedCmPerSecond * AgeSeconds);
	FCollisionObjectQueryParams Objects;
	Objects.AddObjectTypesToQuery(ECC_Pawn);
	Objects.AddObjectTypesToQuery(ECC_WorldStatic);
	Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
	FCollisionQueryParams Query(SCENE_QUERY_STAT(DreamSkillProjectile), false, this);
	if (AActor* Caster = Shot.Caster.Get()) { Query.AddIgnoredActor(Caster); }
	TArray<FHitResult> Contacts;
	GetWorld()->SweepMultiByObjectType(Contacts, Start, End, FQuat::Identity, Objects,
		FCollisionShape::MakeSphere(Shot.RadiusCm), Query);

	// Object queries collect all contacts. Resolve a blocking surface before a pawn at the same distance.
	Contacts.Sort([](const FHitResult& A, const FHitResult& B)
	{
		if (A.Time != B.Time) { return A.Time < B.Time; }
		const bool bPawnA = A.GetComponent() && A.GetComponent()->GetCollisionObjectType() == ECC_Pawn;
		const bool bPawnB = B.GetComponent() && B.GetComponent()->GetCollisionObjectType() == ECC_Pawn;
		return !bPawnA && bPawnB;
	});
	for (const FHitResult& Contact : Contacts)
	{
		UPrimitiveComponent* Component = Contact.GetComponent();
		if (!Component) { continue; }
		if (Component->GetCollisionObjectType() != ECC_Pawn)
		{
			if (Component->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block) { continue; }
			SetActorLocation(Contact.Location);
			FinishFlight(EDreamSkillProjectileEnd::Blocked);
			return;
		}
		AActor* Candidate = Contact.GetActor();
		if (!IsValid(Candidate) || HitActors.Contains(Candidate)) { continue; }
		const bool bAccepted = !Shot.IsTarget || Shot.IsTarget(*Candidate);
		if (bFinished) { return; }
		if (!bAccepted || !IsValid(Candidate)) { continue; }
		SetActorLocation(Contact.Location);
		if (bFinished) { return; }
		if (Shot.Definition.Policy != TEXT("OncePerTarget"))
		{
			FinishFlight(EDreamSkillProjectileEnd::Hit, &Contact);
			return;
		}
		HitActors.Add(Candidate);
		OnHit.Broadcast(Shot, Contact);
		if (bFinished) { return; }
	}
	SetActorLocation(End);
	if (AgeSeconds >= Lifetime) { FinishFlight(EDreamSkillProjectileEnd::Expired); }
}

void ADreamSkillProjectileActor::FinishFlight(EDreamSkillProjectileEnd Reason, const FHitResult* Impact)
{
	if (bFinished) { return; }
	// Retire before callbacks, including an impact listener that destroys the projectile immediately.
	bFinished = true;
	SetActorTickEnabled(false);
	if (Impact) { OnHit.Broadcast(Shot, *Impact); }
	OnFinished.Broadcast(Shot, Reason);
	if (Reason != EDreamSkillProjectileEnd::Removed && IsValid(this) && !IsActorBeingDestroyed()) { Destroy(); }
}

void ADreamSkillProjectileActor::EndPlay(const EEndPlayReason::Type Reason)
{
	FinishFlight(EDreamSkillProjectileEnd::Removed);
	Super::EndPlay(Reason);
}

void ADreamSkillProjectileActor::Destroyed()
{
	// RouteEndPlay skips actors destroyed before BeginPlay.
	FinishFlight(EDreamSkillProjectileEnd::Removed);
	Super::Destroyed();
}
