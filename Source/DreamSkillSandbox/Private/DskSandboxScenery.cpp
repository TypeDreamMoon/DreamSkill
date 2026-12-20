// Copyright DreamMoon. All Rights Reserved.

#include "DskSandboxScenery.h"

#include "DreamSkillProjectile.h"
#include "DreamSkillSandboxTypes.h"
#include "DreamSkillDefinition.h"
#include "DreamSkillSandboxPair.h"
#include "DskSandboxScenerySet.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include <type_traits>
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#endif

namespace UE::DreamSkill::Sandbox
{
	FPairBuilder& TrainingPairBuilder()
	{
		static FPairBuilder Builder;
		return Builder;
	}

	struct FScenery::FImpl
	{
		FScenerySet Set;
		TStrongObjectPtr<USkeletalMesh> Manny, Quinn;
		TStrongObjectPtr<UAnimSequence> Idle, Jog, Swing, Shoot, Charged, Stagger, Death;

		TStrongObjectPtr<UAnimSequence> MoonCast, MoonReaction;
		bool bTriedBake = false;

		void PreparePair(UDreamSkillSet* Skills, const FFrame& Frame)
		{
			if (bTriedBake || !FApp::CanEverRender() || Frame.Slot != TEXT("Execute") || Frame.Units.IsEmpty() ||
				!TrainingPairBuilder().IsBound() || !Skills) { return; }
			const auto* Skill = Skills->FindSkill(Frame.Slot);
			const auto* Action = Skill ? Skill->FindAction(Frame.Units[0].Action) : nullptr;
			if (!Action || !Action->Pair.bEnabled || Action->Pair.InitiatorPose != TEXT("MoonStrike")) { return; }
			bTriedBake = true;
			UAnimSequence* Cast = nullptr;
			UAnimSequence* Reaction = nullptr;
			if (TrainingPairBuilder().Execute(*Action, Manny.Get(), Quinn.Get(), Idle.Get(), Cast, Reaction))
			{
				MoonCast.Reset(Cast);
				MoonReaction.Reset(Reaction);
			}
		}

		struct FModel
		{
			TWeakObjectPtr<ACharacter> Actor;
			TWeakObjectPtr<UAnimSequence> Playing;
			TWeakObjectPtr<UStaticMeshComponent> Weapon;
			FVector Previous = FVector::ZeroVector;
			int32 HP = 0, HitMs = -1000, MoveMs = -1000;
			double Stride = 0;

			void Pose(UAnimSequence* Anim, double Phase)
			{
				auto* Mesh = Actor->GetMesh();
				if (Playing.Get() != Anim) { Mesh->SetAnimation(Anim); Playing = Anim; }
				Mesh->SetPosition(float(FMath::Clamp(Phase, 0., 1.) * Anim->GetPlayLength()), false);
				Mesh->TickAnimation(0.f, false);
				Mesh->RefreshBoneTransforms();
				Mesh->UpdateChildTransforms();
			}
		};

		TMap<int32, FModel> Models;
		TArray<TWeakObjectPtr<UStaticMeshComponent>> Bolts;

		bool Load(FString& Error)
		{
#if WITH_EDITOR
			if (!FModuleManager::Get().IsModuleLoaded(TEXT("AnimationData")))
			{
				Error = TEXT("沙盒人偶需要 Animation Data 及 Control Rig，请在插件管理器启用后重启。");
				return false;
			}
#endif
			const FString Root = TEXT("/Game/Characters/");
			TRefCountPtr<UE::PackageName::IMountPoint> Mount;
			if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
			{
				const FString Content = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
				if (FPaths::DirectoryExists(Content)) { Mount = FPackageName::RegisterMountPoint(Root, Content); }
			}
			ON_SCOPE_EXIT { if (Mount) { FPackageName::UnRegisterMountPoint(Mount); } };
			TArray<UObject*> Assets;
			auto Get = [&Assets, &Root](auto& Ref, const TCHAR* Relative)
			{
				const FString Path = Root + TEXT("Mannequins/") + Relative;
				if (!FPackageName::DoesPackageExist(Path)) { return false; }
				using T = std::remove_pointer_t<decltype(Ref.Get())>;
				Ref.Reset(LoadObject<T>(nullptr, *(Path + TEXT(".") + FPaths::GetCleanFilename(Path))));
				Assets.Add(Ref.Get());
				return Ref.IsValid();
			};
			if (!Get(Manny, TEXT("Meshes/SKM_Manny_Simple")) || !Get(Quinn, TEXT("Meshes/SKM_Quinn_Simple"))
				|| !Get(Idle, TEXT("Anims/Unarmed/MM_Idle")) || !Get(Jog, TEXT("Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd"))
				|| !Get(Swing, TEXT("Anims/Unarmed/Attack/MM_Attack_01")) || !Get(Shoot, TEXT("Anims/Unarmed/Attack/MM_Attack_02"))
				|| !Get(Charged, TEXT("Anims/Unarmed/Attack/MM_ChargedAttack"))
				// Rifle hit reactions are additive. Use the full-body brace and recovery
				// from the landing clip on this single-node character instead.
				|| !Get(Stagger, TEXT("Anims/Unarmed/Jump/MM_Land"))
				|| !Get(Death, TEXT("Anims/Death/MM_Death_Front_01")))
			{
				Error = TEXT("Sandbox requires UE template Manny, Quinn and mannequin animations.");
				return false;
			}
#if WITH_EDITOR
			FAssetCompilingManager::Get().FinishCompilationForObjects(Assets);
#endif
			for (auto* Clip : {Idle.Get(), Jog.Get(), Swing.Get(), Shoot.Get(), Charged.Get(), Stagger.Get(), Death.Get()})
			{
				if (!Clip->GetSkeleton() || Clip->IsValidAdditive() || Clip->GetSkeleton() != Manny->GetSkeleton() ||
					Clip->GetSkeleton() != Quinn->GetSkeleton() || Clip->GetPlayLength() <= 0.f)
				{
					Error = FString::Printf(TEXT("Incompatible mannequin clip %s."), *Clip->GetName());
					return false;
				}
			}
			return true;
		}

		void Dress(FModel& Model, const FUnit& Unit)
		{
			Model = {};
			Model.Actor = Unit.Body;
			Model.Previous = Unit.Position;
			Model.HP = Unit.HP;
			auto* Actor = Unit.Body.Get();
			auto* Mesh = Actor->GetMesh();
			Mesh->SetDisablePostProcessBlueprint(true);
			Mesh->SetSkeletalMesh(Unit.Id ? Quinn.Get() : Manny.Get());
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetRelativeLocationAndRotation(FVector(0,0,-90), FRotator(0,-90,0));
			Mesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
			Mesh->SetComponentTickEnabled(false);
			Model.Pose(Idle.Get(), .35);
			const FLinearColor Tint = Unit.Team ? FLinearColor(.96f,.066f,.023f) :
				Unit.Id ? FLinearColor(.035f,.41f,1.f) : FLinearColor(.035f,.96f,.36f);
			for (int32 Index = 0; Index < Mesh->GetNumMaterials(); ++Index)
			{
#if WITH_EDITOR
				if (auto* Parent = Mesh->GetMaterial(Index); Parent && FApp::CanEverRender()) { Parent->EnsureIsComplete(); }
#endif
				if (auto* Mat = Mesh->CreateDynamicMaterialInstance(Index)) { Mat->SetVectorParameterValue(TEXT("Paint Tint"), Tint); }
			}
			const FName Hand = TEXT("hand_r");
			auto* Weapon = NewObject<UStaticMeshComponent>(Actor);
			Weapon->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Weapon->SetCanEverAffectNavigation(false);
			Weapon->SetCastShadow(false);
			Weapon->SetStaticMesh(Set.Blade.Get());
			Weapon->SetMaterial(0, Set.Neon(Actor, Unit.Team ? FLinearColor(3.5f,.12f,.01f) : FLinearColor(.06f,1.85f,3.f)));
			Weapon->SetupAttachment(Mesh, Hand);
			Weapon->RegisterComponent();
			const FQuat Tilt = Actor->GetActorQuat() * FRotator(38,0,-10).Quaternion();
			Weapon->SetWorldTransform(FTransform(Tilt, Mesh->GetSocketLocation(Hand)+Tilt.RotateVector({0,0,36}), {.09,.09,.84}));
			Model.Weapon = Weapon;
		}

		void Sample(const FUnit& Unit, int32 Now)
		{
			if (!Unit.Body.IsValid()) { return; }
			auto& Model = Models.FindOrAdd(Unit.Id);
			if (Model.Actor != Unit.Body) { Dress(Model, Unit); }
			if (Unit.HP < Model.HP) { Model.HitMs = Now; }
			Model.HP = Unit.HP;
			const double Step = FVector::Dist2D(Unit.Position, Model.Previous);
			Model.Previous = Unit.Position;
			if (Step > .01)
			{
				Model.Stride = FMath::Fmod(Model.Stride + Step/255., 1.);
				Model.MoveMs = Now;
			}
			const double T = Unit.ActionMs;
			const double SinceHit = Now - Model.HitMs;
			const bool bLead = Unit.Action == TEXT("PairUp") && MoonCast;
			const bool bReaction = Unit.Action == TEXT("MoonStagger") && MoonReaction && T <= 800.;
			// This execution uses a palm contact. Hide the training blades while the hand is constrained.
			if (auto* Prop = Model.Weapon.Get()) { Prop->SetVisibility(Unit.HP > 0 && !bLead && !bReaction); }
			if (bLead || bReaction)
			{
				Model.Pose(bLead ? MoonCast.Get() : MoonReaction.Get(), T / 1800.);
			}
			else if (Unit.HP <= 0)
			{
				Model.Pose(Death.Get(), SinceHit / (1000.*Death->GetPlayLength()));
			}
			else if (Unit.Action == TEXT("MoonStagger") && T >= 450.)
			{
				Model.Pose(Stagger.Get(), .05 + .48*(T-450.)/350.);
			}
			else if (Unit.Action == TEXT("PairUp"))
			{
				Model.Pose(Charged.Get(), T <= 450. ? .39*T/450. : T <= 800. ?
					.39 + .18*(T-450.)/350. : .57 + .43*(T-800.)/1000.);
			}
			else if (Unit.Action == TEXT("Cast"))
			{
				// Same strike phase before, during and after the Starfall camera handoff.
				const double Impact = .2 + .36*1600./1550.;
				Model.Pose(Charged.Get(), T < 1200. ? .2*T/1200. : T <= 2800. ? .2 + .36*(T-1200.)/1550. :
					FMath::Lerp(Impact, 1., FMath::SmoothStep(2800., 3600., T)));
			}
			else if (Unit.Action == TEXT("Swing")) { Model.Pose(Swing.Get(), T/480.); }
			else if (Unit.Action == TEXT("Shoot")) { Model.Pose(Shoot.Get(), T/560.); }
			else if (SinceHit < 300.) { Model.Pose(Stagger.Get(), SinceHit/300.); }
			else if (Now - Model.MoveMs < 45 && Unit.Action.IsNone()) { Model.Pose(Jog.Get(), Model.Stride); }
			else { Model.Pose(Idle.Get(), FMath::Fmod(.35 + Unit.Id*.13 + Now/(1000.*Idle->GetPlayLength()), 1.)); }
		}

		void Projectiles(const FFrame& Frame)
		{
			Bolts.RemoveAllSwap([](const auto& Bolt) { return !Bolt.IsValid(); });
			if (!Frame.Projectiles || Frame.Units.IsEmpty() || !Frame.Units[0].Body.IsValid()) { return; }
			for (TActorIterator<ADreamSkillProjectileActor> It(Frame.Units[0].Body->GetWorld()); It; ++It)
			{
				auto* Shot = *It;
				if (Shot->FindComponentByClass<UStaticMeshComponent>() ||
					!Frame.Units.ContainsByPredicate([Shot](const FUnit& Unit) { return Unit.Body.Get() == Shot->GetOwner(); })) { continue; }
				auto* Bolt = NewObject<UStaticMeshComponent>(Shot);
				Bolt->SetupAttachment(Shot->GetRootComponent());
				Bolt->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Bolt->SetCanEverAffectNavigation(false);
				Bolt->SetCastShadow(false);
				Bolt->SetStaticMesh(Set.Sphere.Get());
				Bolt->SetMaterial(0, Set.Neon(Shot, {2.9f,6.2f,12.f}));
				const double Diameter = Shot->GetLaunch().RadiusCm * 2.;
				Bolt->SetRelativeScale3D(FVector(2.*Diameter, Diameter, Diameter)*.01);
				Bolt->RegisterComponent();
				Bolts.Add(Bolt);
			}
		}
	};

	FScenery::FScenery() = default;
	FScenery::~FScenery() { Stop(); }

	bool FScenery::Build(UWorld& World, const FConfig& Config, FString& Error)
	{
		Stop();
		Impl = MakeUnique<FImpl>();
		if (!Impl->Load(Error) || !Impl->Set.Build(World, Config.Map, false, Error)) { Stop(); return false; }
		return true;
	}

	bool FScenery::BuildOcean(UWorld& World, FString& Error)
	{
		Stop();
		Impl = MakeUnique<FImpl>();
		if (!Impl->Set.Build(World, EMap::Court, true, Error)) { Stop(); return false; }
		return true;
	}

	void FScenery::Update(const FFrame& Frame, UDreamSkillSet* Skills)
	{
		if (!Impl || !Impl->Manny) { return; }
		Impl->PreparePair(Skills, Frame);
		for (const auto& Unit : Frame.Units) { Impl->Sample(Unit, Frame.Ms); }
		Impl->Projectiles(Frame);
	}

	void FScenery::Stop()
	{
		if (!Impl) { return; }
		for (auto& Model : Impl->Models)
		{
			if (Model.Value.Weapon.IsValid()) { Model.Value.Weapon->DestroyComponent(); }
		}
		for (auto& Bolt : Impl->Bolts) { if (Bolt.IsValid()) { Bolt->DestroyComponent(); } }
		if (Impl->Set.Stage.IsValid()) { Impl->Set.Stage->Destroy(); }
		Impl.Reset();
	}
}
