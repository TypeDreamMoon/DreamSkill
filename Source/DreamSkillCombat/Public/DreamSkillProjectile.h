// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillExecution.h"
#include "GameFramework/Actor.h"
#include "DreamSkillProjectile.generated.h"

class ADreamSkillProjectileActor;

enum class EDreamSkillProjectileEnd : uint8
{
	Hit,
	Blocked,
	TargetLost,
	Expired,
	Removed
};

/** Copied at launch. The handle identifies the original cast even after the caster leaves play. */
struct DREAMSKILLCOMBAT_API FDreamSkillProjectileLaunch
{
	TWeakObjectPtr<AActor> Caster;
	/** Optional lock. Losing it terminates flight, aiming without a lock uses Direction alone. */
	TWeakObjectPtr<AActor> Target;
	TSubclassOf<ADreamSkillProjectileActor> Class;
	FDreamSkillActionHandle Handle;
	FName SkillId;
	FDreamSkillProjectile Definition;
	FVector Origin = FVector::ZeroVector;
	FVector Direction = FVector::ZeroVector;
	float RadiusCm = 3.f;
	float Power = 0.f;
	TMap<FName, float> Snapshot;
	/** Optional predicate for Pawn object types. Capture by value or weak reference. */
	TFunction<bool(AActor&)> IsTarget;
	bool bAutoAdvance = true;
};

/** Independent straight-line flight. Only the projectile owns its clock and hit history. */
UCLASS(Blueprintable)
class DREAMSKILLCOMBAT_API ADreamSkillProjectileActor : public AActor
{
	GENERATED_BODY()

public:
	ADreamSkillProjectileActor();
	static ADreamSkillProjectileActor* Spawn(const FDreamSkillProjectileLaunch& Launch);
	const FDreamSkillProjectileLaunch& GetLaunch() const { return Shot; }

	DECLARE_MULTICAST_DELEGATE_TwoParams(FImpact, const FDreamSkillProjectileLaunch&, const FHitResult&);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FCompletion, const FDreamSkillProjectileLaunch&, EDreamSkillProjectileEnd);
	FImpact OnHit;
	FCompletion OnFinished;

	/** Only accepted for manual launches (bAutoAdvance=false). */
	void AdvanceFlight(double DeltaSeconds);
	virtual void Destroyed() override;

protected:
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	friend class UDreamSkillCombatComponent;
	void StartAutoFlight(double ElapsedSeconds);
	void Fly(double DeltaSeconds);
	void FinishFlight(EDreamSkillProjectileEnd Reason, const FHitResult* Impact = nullptr);

	FDreamSkillProjectileLaunch Shot;
	TSet<TWeakObjectPtr<AActor>> HitActors;
	double AgeSeconds = 0, AgeResidual = 0;
	double BirthWorldSeconds = -1.;
	bool bFinished = true;
	bool bAdvancing = false;
};
