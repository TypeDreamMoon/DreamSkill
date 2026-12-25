// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "DreamSkillResponse.h"
#include "DreamCourt.generated.h"

class UDreamSkillComponent;
class UDreamSkillCombatComponent;
class UDreamSkillPresentationComponent;
class UDreamSkillAnimator;
class UDreamSkillSet;
class UAnimSequence;
class ADreamCourtMode;
struct FDreamSkillImpact;
struct FDreamSkillAction;

UCLASS()
class ADreamCourtFighter final : public ACharacter
{
	GENERATED_BODY()
public:
	ADreamCourtFighter();
	bool EquipCourt(ADreamCourtMode& Arena, bool Enemy, bool Polearm);
	void ResetRound(FVector At);
	void Step(float Seconds);
	void TryInput(FName Intent);
	bool StartMove(FName Intent);
	void CancelMove();
	void SkipPerformance();
	void EndScore();
	void React(FName Pose);
	bool Impact(const FDreamSkillImpact& Contact);
	void SyncGuard();
	bool ReadyToFinish() const;
	void Face(AActor* Other);
	void BindPrism();
	void PlanPrism();
	void DropPrismPlan();
	TOptional<FTransform> PlannedPrismAnchor;
	double PrismPlanExpiry = 0.;
	void UpdateWeapon();
	void StartExecution();
	void ReleaseExecution();
	float Cooldown(FName Name) const;
	int32 Marker(FName Name) const;
	virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& Out) override;

	UPROPERTY() TObjectPtr<UDreamSkillComponent> Skills;
	UPROPERTY() TObjectPtr<UDreamSkillCombatComponent> Combat;
	UPROPERTY() TObjectPtr<UDreamSkillPresentationComponent> Show;
	UPROPERTY() TObjectPtr<UDreamSkillAnimator> Animator;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Weapon;
	UPROPERTY() TObjectPtr<UDreamSkillSet> Set;
	UPROPERTY() TObjectPtr<ADreamCourtMode> Court;
	UPROPERTY() TObjectPtr<ADreamCourtFighter> Partner;
	UPROPERTY() TMap<FName, TObjectPtr<UAnimSequence>> Poses;
	UPROPERTY() TMap<FString, TObjectPtr<UAnimSequence>> PoseCache;

	TWeakObjectPtr<class UAudioComponent> Voice;
	bool bScoring = false;
	UE::DreamSkill::FReactionState State;
	UE::DreamSkill::FCombatBuffer Buffer;
	TMap<FName, double> ReadyAt;
	const FDreamSkillAction* Action = nullptr;
	double Clock = 0;
	FName Move;
	float Local = 0, MaxHP = 0, Energy = 0, PowerScale = 1;
	float HitFlash = 0, Knockdown = 0;
	bool bEnemy = false, bLance = false, bCaught = false, bConfirmed = false, bStaggerPending = false;
	bool bDeathPose = false, bSkip = false, bAirSpent = false;
	FVector Direction = FVector::ForwardVector;
	FVector BindStart = FVector::ZeroVector;
	FVector BindGoal = FVector::ZeroVector;
	int32 Phase = 1;
};

UCLASS()
class ADreamCourtController final : public APlayerController
{
	GENERATED_BODY()
public:
	virtual void PostProcessInput(const float DeltaTime, const bool bGamePaused) override;
};

UCLASS()
class ADreamCourtHUD final : public AHUD
{
	GENERATED_BODY()
public:
	virtual void DrawHUD() override;
};

UCLASS()
class ADreamCourtMode final : public AGameModeBase
{
	GENERATED_BODY()
public:
	ADreamCourtMode();
	virtual void InitGame(const FString& MapName, const FString& Options, FString& Error) override;
	virtual void StartPlay() override;
	virtual void Tick(float Delta) override;
	void ResetDuel();
	void Key(FKey Button, bool Down);
	void Signal(const FString& Text, float Strength = 0);
	void Spar(float Seconds);
	void Controls(float Seconds);
	bool BuildFloor(UWorld& World, bool Stage);
	void Probe(float Seconds);
	void ReviewCinema(float Seconds);
	void Record(FName Event);
	void Screenshot(const FString& Label);

	UPROPERTY() TObjectPtr<ADreamCourtFighter> Hero;
	UPROPERTY() TObjectPtr<ADreamCourtFighter> Boss;
	UPROPERTY() TObjectPtr<APlayerController> PC;
	UPROPERTY() TObjectPtr<UStaticMesh> Block;
	UPROPERTY() TObjectPtr<UStaticMesh> Disc;
	UPROPERTY() TObjectPtr<UStaticMesh> Globe;
	UPROPERTY() TObjectPtr<UMaterialInterface> Glow;
	UPROPERTY() TObjectPtr<UMaterialInterface> Matte;
#if WITH_EDITORONLY_DATA
	UPROPERTY(Transient) TObjectPtr<UDreamSkillSet> PreviewSet;
#endif

#if WITH_EDITOR
	void TakeScenePreview();
	float PreviewDelay = -1.f;
#endif

	FVector2D Axis = FVector2D::ZeroVector;
	float Yaw = 0, Pitch = 15, Shake = 0, CaptionTime = 0, Think = 1, Charge = -1, Respawn = 0;
	int32 Turn = 0, Hits = 0, Best = 0;
	float Chain = 0;
	bool bAI = true, bLock = true, bHints = true, bReady = false;
	FString Caption;
	bool bProbe = false, bCinema = false;
	TSharedPtr<class FDreamSkillSpaceBudget> StageBudget;
	double BudgetLastFrame = 0.;
	bool bAdaptiveStage = true;
#if !UE_BUILD_SHIPPING
	TSharedPtr<class FCourtGPUProbe> GPUProbe;
#endif
	int32 Beat = 0, Frame = 0;
	float BeatTime = 0;
	TMap<FName, int32> Events;
	FVector CheckPosition = FVector::ZeroVector;
};
