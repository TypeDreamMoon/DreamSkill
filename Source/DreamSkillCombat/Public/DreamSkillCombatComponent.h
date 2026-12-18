// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCombatDriver.h"
#include "DreamSkillCollision.h"
#include "DreamSkillDefense.h"
#include "DreamSkillProjectile.h"
#include "DreamSkillCombatComponent.generated.h"

class UCurveFloat;
class UDreamSkillNumbers;
class USceneComponent;
class UDreamSkillComponent;
class UDreamSkillRouter;

/** Values fixed for one action. Project-specific formulas are evaluated before payment. */
struct DREAMSKILLCOMBAT_API FDreamSkillImpact
{
	TWeakObjectPtr<AActor> Source, Target;
	FDreamSkillActionHandle Handle;
	FName Skill, Hit, Effect;
	int32 EventIndex = INDEX_NONE;
	double AtMs = 0;
	FVector Point = FVector::ZeroVector;
	float Power = 0.f;
	TMap<FName, float> Snapshot;
};

struct DREAMSKILLCOMBAT_API FDreamSkillCombatStats
{
	int32 Samples = 0, ClosingSweeps = 0, Interpolated = 0, Confirmed = 0, Denied = 0, Spawned = 0;
	FName Fault;
};

/** Optional authority combat binding. Project callbacks must use weak captures for external UObjects.
 * Copies of the launch filter and effect callback may outlive the action and its caster. */
UCLASS(ClassGroup=(DreamSkill), meta=(BlueprintSpawnableComponent))
class DREAMSKILLCOMBAT_API UDreamSkillCombatComponent : public UDreamSkillCombatDriver
{
	GENERATED_BODY()
public:
	bool Bind(UDreamSkillComponent* Host, UDreamSkillRouter* Router = nullptr);
	/** Optional explicit source for socket tracks. Self origins use the owner transform. */
	UPROPERTY(Transient)
	TObjectPtr<USceneComponent> Weapon;
	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UCurveFloat>> Curves;
	UPROPERTY(Transient)
	TMap<FName, TSubclassOf<ADreamSkillProjectileActor>> ProjectileClasses;

	/** Sample exact world transforms for historical poses. Return false if unavailable. */
	TFunction<bool(FName, double, FTransform&)> PoseAt;
	/** Check team, tags or project targeting policy. Required for named filters. */
	TFunction<bool(FName, AActor&)> CanTarget;
	TFunction<uint64(AActor&)> TargetId;
	/** Capture extra attributes at action entry. ElapsedMs includes all prior phases of this cast. */
	TFunction<bool(const FDreamSkillRequest&, int64, TMap<FName, float>&)> Capture;
	/** Optional legacy override. Without this override, evaluate authored parameters, snapshots and powers. */
	TFunction<bool(const FString&, const TMap<FName, float>&, float&)> EvaluatePower;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="DreamSkill")
	TObjectPtr<UDreamSkillNumbers> Numbers;
	/** Return true only on confirmed application, e.g. an accepted GameplayEffect. */
	TFunction<bool(const FDreamSkillImpact&)> ApplyEffect;
	/** event/apply is authoritative. Only a successful project effect may publish its signal. */
	TFunction<bool(const FDreamSkillActionHandle&, FName /*Effect*/, FName /*Role*/)> ApplyTimedEffect;
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FGameplaySignal, FDreamSkillActionHandle, FName, int32);
	FGameplaySignal OnGameplayEvent;
	TFunction<bool(FName, FVector&)> ResolveMotion;
	/** World origin and forward direction. Called at preflight and again at actual launch. */
	TFunction<bool(FName, FName, double, FVector&, FVector&)> Aim;
	TWeakObjectPtr<AActor> LockedTarget;
	bool bEnableMotion = true;
	bool bManualProjectiles = false;
	bool bCheckVisibility = false;
	bool bBlocking = false, bParrying = false;
	int32 MaxTargetsPerEvent = 0;
	FCollisionObjectQueryParams Objects = FCollisionObjectQueryParams(ECC_Pawn);

	DECLARE_MULTICAST_DELEGATE_OneParam(FImpactEvent, const FDreamSkillImpact&);
	FImpactEvent OnImpact;
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FHandler, FName, AActor*, const TArray<FString>&);
	FHandler OnHandler;
	DECLARE_MULTICAST_DELEGATE_OneParam(FSpawned, ADreamSkillProjectileActor*);
	FSpawned OnProjectile;
	DECLARE_MULTICAST_DELEGATE_TwoParams(FFault, FDreamSkillActionHandle, FName);
	FFault OnFault;
	const FDreamSkillCombatStats& Stats() const { return Counters; }
	const FString& LastError() const { return Failure; }
	EDreamSkillDefense Defend(FName DamageType);

	virtual FName Prepare(const FDreamSkillRequest& Request, int64 ExecutionMs, TSharedPtr<FDreamSkillPreparedCombat>& Out) override;
	virtual bool BeginAction(const FDreamSkillRequest& Request, const TSharedPtr<FDreamSkillPreparedCombat>& Prepared) override;
	virtual bool Advance(const FDreamSkillActionHandle& Handle, int32 LocalMs, double ExclusiveCutoffMs) override;
	virtual void EndAction(const FDreamSkillActionHandle& Handle, bool bInterrupted) override;
	virtual bool ImmuneToStagger(double LocalMs) const override;
protected:
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	struct FRun;
	TSharedPtr<FRun> Current;
	TWeakObjectPtr<UDreamSkillComponent> Host;
	TWeakObjectPtr<UDreamSkillRouter> Routes;
	FString Failure;
	FDreamSkillCombatStats Counters;
	bool Fault(FRun& Run, FName Reason);
	bool DispatchHit(FRun& Run, int32 SampleIndex);
	bool DispatchProjectile(FRun& Run, int32 LaunchIndex);
	bool UpdateMotion(FRun& Run, int32 AtMs);
	bool ReadPose(FRun& Run, FName Name, double AtMs, FTransform& Out);
};
