// Copyright DreamMoon. All Rights Reserved.

#include "DreamCourt.h"
#include "DreamCourtAnim.h"
#include "CourtChoreography.h"
#include "CourtRegalia.h"
#include "CourtArms.h"
#include "DreamAnimSet.h"
#include "DreamSkillAnimator.h"
#include "DreamSkillCombatComponent.h"
#include "DreamSkillComponent.h"
#include "DreamSkillPresentationComponent.h"
#include "DreamSkillProjectBackend.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

ADreamCourtFighter::ADreamCourtFighter()
{
	Skills = CreateDefaultSubobject<UDreamSkillComponent>(TEXT("CourtSkills"));
	Combat = CreateDefaultSubobject<UDreamSkillCombatComponent>(TEXT("CourtCombat"));
	Show = CreateDefaultSubobject<UDreamSkillPresentationComponent>(TEXT("CourtPresentation"));
	Weapon = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PrismBlade"));
	Weapon->SetupAttachment(GetRootComponent());
	Weapon->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Weapon->SetCastShadow(false);
	GetCapsuleComponent()->InitCapsuleSize(40, 90);
	GetMesh()->SetRelativeLocationAndRotation(FVector(0,0,-90), FRotator(0,-90,0));
	GetMesh()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	GetCharacterMovement()->bRunPhysicsWithNoController = true;
	GetCharacterMovement()->GravityScale = 1.65f;
	GetCharacterMovement()->JumpZVelocity = 670;
	GetCharacterMovement()->BrakingDecelerationWalking = 2600;
	GetCharacterMovement()->MaxWalkSpeed = 510;
	GetCharacterMovement()->bUseControllerDesiredRotation = false;
	bUseControllerRotationYaw = false;
}

bool ADreamCourtFighter::EquipCourt(ADreamCourtMode& Arena, bool Enemy, bool Polearm)
{
	const TCHAR* Id = Enemy ? TEXT("CourtRegent") : Polearm ? TEXT("CourtLance") : TEXT("CourtBlade");
	UDreamSkillSet* Content = nullptr;
#if WITH_EDITOR
	if (!Enemy && Arena.PreviewSet && Arena.PreviewSet->SetId == Id) { Content = Arena.PreviewSet; }
#endif
	if (!Content) { Content = LoadObject<UDreamSkillSet>(nullptr, *FString::Printf(TEXT("/Game/GlassCourt/%s.%s"), Id, Id)); }
	auto* Body = LoadObject<USkeletalMesh>(nullptr, Polearm ?
		TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple") :
		TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
	auto* Graph = LoadClass<UDreamCourtAnim>(nullptr, TEXT("/Game/GlassCourt/AB_GlassCourt.AB_GlassCourt_C"));
	if (!Content || !Body || !Graph) { return false; }

	// Resolve the full set before changing the equipped graph. Nothing loads at contact time.
	TMap<FName, TObjectPtr<UAnimSequence>> Next;
	auto Load = [this, &Next](FName Key, const TCHAR* Path)
	{
		const FString Name(Path);
		const FString Object = TEXT("/Game/Characters/Mannequins/Anims/") + Name + TEXT(".") + FPaths::GetCleanFilename(Name);
		auto& Pose = PoseCache.FindOrAdd(Object);
		if (!Pose)
		{
			Pose = LoadObject<UAnimSequence>(nullptr, *Object);
			// Skill time drives the pose. Only CMC may write displacement. Keep the source immutable.
			if (Pose && Pose->HasRootMotion())
			{
				Pose = DuplicateObject<UAnimSequence>(Pose.Get(), this);
				Pose->SetFlags(RF_Transient);
				Pose->bEnableRootMotion = false;
				Pose->bForceRootLock = true;
				Pose->RootMotionRootLock = ERootMotionRootLock::AnimFirstFrame;
			}
		}
		Next.Add(Key, Pose);
	};
	const auto* First = TEXT("Unarmed/Attack/MM_Attack_01");
	const auto* Second = TEXT("Unarmed/Attack/MM_Attack_02");
	const auto* Third = TEXT("Unarmed/Attack/MM_Attack_03");
	const auto* Charged = TEXT("Unarmed/Attack/MM_ChargedAttack");
	Load("Cut1", Polearm ? Second : First);
	Load("Cut2", Polearm ? Third : Second);
	Load("Cut3", Polearm ? First : Third);
	Load("Cut4", Polearm ? Second : First);
	Load("Cut5", Charged);
	Load("Heavy", Charged);
	Load("Rise", Second);
	Load("Air", Third);
	Load("Rush", Polearm ? First : Third);
	Load("Guard", TEXT("Unarmed/MM_Idle"));
	Load("Counter", Charged);
	Load("Dodge", TEXT("Unarmed/Jump/MM_Dash"));
	Load("Hurt", TEXT("Rifle/HitReact/MM_HitReact_Front_Hvy_01"));
	Load("Dead", TEXT("Death/MM_Death_Back_01"));
	auto* Moves = NewObject<UDreamAnimSet>(this);
	Moves->Skeleton = Body->GetSkeleton();
	TArray<TPair<FName,FName>> Slots;
	for (const auto& Slot : Next)
	{
		if (!Slot.Value || Slot.Value->GetSkeleton() != Moves->Skeleton) { return false; }
		Slots.Emplace(Slot.Key, TEXT("AnimSequence"));
	}
	Moves->SyncSlots(Content->AnimBlueprint, Slots);
	for (const auto& Slot : Next)
	{
		if (!Moves->SetAsset(Content->AnimBlueprint, Slot.Key, Slot.Value)) { return false; }
	}

	CancelMove();
	Skills->Unequip();
	Court = &Arena;
	Set = Content;
	bEnemy = Enemy;
	bLance = Polearm;
	Poses = MoveTemp(Next);
	GetMesh()->SetSkeletalMesh(Body);
	GetMesh()->SetAnimInstanceClass(Graph);
	GetMesh()->InitAnim(true);
	if (!GetMesh()->GetAnimInstance()) { return false; }
	GetMesh()->GetAnimInstance()->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
	const FLinearColor Tint = bEnemy ? FLinearColor(.88f,.054f,.03f) :
		bLance ? FLinearColor(1,.46f,.07f) : FLinearColor(.022f,.54f,1);
	for (int32 I=0; I<GetMesh()->GetNumMaterials(); ++I)
	{
		if (auto* M = GetMesh()->CreateDynamicMaterialInstance(I, Body->GetMaterials()[I].MaterialInterface))
		{
			M->SetVectorParameterValue(TEXT("Paint Tint"),bEnemy ? FLinearColor(.18f,.016f,.022f) :
				bLance ? FLinearColor(.13f,.115f,.115f) : FLinearColor(.02f,.065f,.17f));
		}
	}
	UE::GlassCourt::Dress(*this, *GetMesh());
	Weapon->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetNotIncludingScale, TEXT("hand_r"));
	Weapon->SetStaticMesh(bLance ? Arena.Disc : Arena.Block);
	auto* Neon = UMaterialInstanceDynamic::Create(Arena.Glow, Weapon);
	Neon->SetVectorParameterValue(TEXT("Color"), Tint*3.3f);
	Weapon->SetMaterial(0, Neon);
	Weapon->SetRelativeScale3D(bLance ? FVector(.009,.009,2.05) : FVector(.009,.009,1.12));
	Weapon->SetRelativeRotation(FRotator(0,0,-90));
	Weapon->SetRelativeLocation(FVector(0,bLance?21:44,0));
	UE::GlassCourt::Forge(*this,*Weapon);

	FDreamSkillProjectHooks Policy;
	Policy.Validate = [this](const FDreamSkillRequest& R) -> FName
	{
		if (State.Health <= 0) { return TEXT("Defeated"); }
		if (R.bInternal) { return NAME_None; }
		if (Cooldown(R.Slot) > 0) { return TEXT("Cooldown"); }
		for (const auto& Cost : R.Definition->Cost)
		{
			if (Cost.Key != TEXT("Energy") || Energy < Cost.Value) { return TEXT("Energy"); }
		}
		return NAME_None;
	};
	Policy.Commit = [this](const FDreamSkillRequest& R) -> FName
	{
		if (!R.bInternal)
		{
			Energy -= R.Definition->Cost.FindRef(TEXT("Energy"));
			ReadyAt.Add(R.Slot, Clock + .001 * R.Definition->CooldownMs);
		}
		return NAME_None;
	};
	Policy.End = [](const FDreamSkillActionHandle&, bool){};
	FString Why;
	auto* Backend = UDreamSkillProjectBackend::Create(*Skills, TEXT("GlassCourt"), MoveTemp(Policy));
	Skills->bAutoAdvance = false;
	Combat->ResolveMotion = [this](FName Key, FVector& Out){ Out = Direction; return Key == TEXT("Direction"); };
	Combat->TargetId = [](AActor& Actor) -> uint64 { return uint64(Actor.GetUniqueID()) + 1; };
	Combat->CanTarget = [this](FName Filter, AActor& Other)
	{
		if (Filter != TEXT("Enemy") || &Other != Partner || Partner->State.Health <= 0) { return false; }
		const FVector Axis = (Other.GetActorLocation()-GetActorLocation()).GetSafeNormal2D();
		return Move == TEXT("Ultimate") || Move == TEXT("Air") || (Move == TEXT("Heavy") && (bEnemy || bLance))
			|| FVector::DotProduct(Axis,GetActorForwardVector()) > -.08;
	};
	const TWeakObjectPtr<ADreamCourtFighter> Self(this);
	Combat->ApplyEffect = [Self](const FDreamSkillImpact& Hit) { return Self.IsValid() && Self->Impact(Hit); };
	Animator = NewObject<UDreamSkillAnimator>(this);
	Animator->ExplicitSet = Moves;
	if (!Skills->Equip(Set, Backend, Why) || !Combat->Bind(Skills) || !Animator->Bind(Skills, Set, GetMesh(), Why)
		|| (!Enemy && !Show->Bind(Skills, Set)))
	{
		UE_LOG(LogTemp, Error, TEXT("DSKCOURT equip failed %s %s"), Id, *Why);
		return false;
	}
	if (!Enemy) { BindPrism(); }
#if WITH_EDITOR
	Skills->ReadDebugResources = [Self](TMap<FName, float>& Out)
	{
		if (Self.IsValid())
		{
			Out.Add(TEXT("Energy"), Self->Energy);
			Out.Add(TEXT("Health"), Self->State.Health);
		}
	};
#endif
	UE_LOG(LogTemp, Display, TEXT("DSKCOURT equip=%s graph=%s slots=%d"), Id, *Graph->GetName(), Slots.Num());
	return true;
}

float ADreamCourtFighter::Cooldown(FName Name) const
{
	return float(FMath::Max(0., ReadyAt.FindRef(Name) - Clock));
}

void ADreamCourtFighter::UpdateWeapon()
{
	const bool HeroBeat = Move=="Ultimate" || Move=="Execute";
	UE::GlassCourt::UpdateDress(*GetMesh(), bCaught ? Partner->Local : HeroBeat ? Local : float(Clock*1000.), HeroBeat || bCaught);
	if (auto* Graph = Cast<UDreamCourtAnim>(GetMesh()->GetAnimInstance()))
	{
		// The duet controls both wrists and the prop through its evaluated pose.
		if (!UE::GlassCourt::WeaponAxis(*this).IsNearlyZero())
		{
			Graph->GripAlpha = 0;
			return;
		}
		const FVector Hand = GetMesh()->GetSocketLocation(TEXT("hand_r"));
		const float Arc = Marker("Impact")>0 ?
			FMath::SmoothStep(-165.f, 170.f, Local-Marker("Impact")) : 0.f;
		const float Angle = bLance ? -47.f : -70.f+Arc*147.f;
		const FVector Axis = GetActorQuat().RotateVector(FRotator(bLance?23.f:18.f+26.f*Arc,Angle,0).Vector());
		Weapon->SetWorldLocationAndRotation(Hand+Axis*(bLance?49:46), FRotationMatrix::MakeFromZ(Axis).Rotator());
		const FVector Grip = Hand + Axis*42.;
		Graph->GripLocation = GetMesh()->GetComponentTransform().InverseTransformPosition(Grip);
		Graph->GripAlpha = bLance && State.Health > 0 && !bCaught && State.Stun <= 0 ? .91f : 0.f;
	}
}
