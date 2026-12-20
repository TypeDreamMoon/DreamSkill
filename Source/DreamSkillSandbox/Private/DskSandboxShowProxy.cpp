// Copyright DreamMoon. All Rights Reserved.

#include "DskSandboxShowProxy.h"
#include "Components/MeshComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace UE::DreamSkill::Sandbox
{
	static void CopyVisual(UMeshComponent& To, UMeshComponent& From)
	{
		To.SetMobility(EComponentMobility::Movable);
		To.SetCollisionEnabled(ECollisionEnabled::NoCollision);
		To.SetGenerateOverlapEvents(false);
		To.SetCanEverAffectNavigation(false);
		for (int32 I = 0; I < From.GetNumMaterials(); ++I)
		{
			UMaterialInterface* Material = From.GetMaterial(I);
			if (auto* Dynamic = Cast<UMaterialInstanceDynamic>(Material))
			{
				// Avoid retaining a material instance owned by the other world.
				auto* Local = UMaterialInstanceDynamic::Create(Dynamic->Parent.Get(), &To);
				if (!Local) { continue; }
				Local->CopyInterpParameters(Dynamic);
				Material = Local;
			}
			if (Material) { To.SetMaterial(I, Material); }
		}
	}

	bool FShowProxy::Spawn(UWorld& World, ACharacter& Hero)
	{
		Stop();
		auto* Source = Hero.GetMesh();
		if (World.bIsTearingDown || Hero.GetWorld() == &World || !IsValid(Source) || !Source->GetSkeletalMeshAsset()) { return false; }
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		auto* Owner = World.SpawnActor<AActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (!Owner) { return false; }
		Actor = Owner;
		// The stage frame is at the feet, facing +X. The mannequin mesh has its own local rotation.
		auto* Root = NewObject<USceneComponent>(Owner, NAME_None, RF_Transient);
		Owner->SetRootComponent(Root);
		Root->RegisterComponent();
		auto* Body = NewObject<UPoseableMeshComponent>(Owner, NAME_None, RF_Transient);
		Mesh = Body;
		Body->SetupAttachment(Root);
		Body->SetSkinnedAssetAndUpdate(Source->GetSkeletalMeshAsset());
		CopyVisual(*Body, *Source);
		Body->RegisterComponent();

		for (USceneComponent* Child : Source->GetAttachChildren())
		{
			auto* Prop = Cast<UStaticMeshComponent>(Child);
			if (!IsValid(Prop) || !Prop->GetStaticMesh() || Prop->GetAttachSocketName() != TEXT("hand_r")) { continue; }
			auto* Blade = NewObject<UStaticMeshComponent>(Owner, NAME_None, RF_Transient);
			SourceWeapon = Prop;
			Weapon = Blade;
			Blade->SetStaticMesh(Prop->GetStaticMesh());
			CopyVisual(*Blade, *Prop);
			Blade->SetupAttachment(Body, Prop->GetAttachSocketName());
			Blade->RegisterComponent();
			break;
		}
		if (Follow(Hero)) { return true; }
		Stop();
		return false;
	}

	bool FShowProxy::Follow(ACharacter& Hero)
	{
		auto* Body = Mesh.Get();
		auto* Source = Hero.GetMesh();
		if (!Actor.IsValid() || !Body || !Body->IsRegistered() || !IsValid(Source) ||
			Body->GetSkinnedAsset() != Source->GetSkinnedAsset() || Source->GetComponentSpaceTransforms().IsEmpty()) { return false; }
		const FTransform Local = Source->GetComponentTransform().GetRelativeTransform(Hero.GetActorTransform());
		Body->SetRelativeTransform(FTransform(Local.GetRotation(), FVector::ZeroVector, Local.GetScale3D()));
		Body->CopyPoseFromSkeletalComponent(Source);
		Body->RefreshBoneTransforms();
		if (!SourceWeapon.IsExplicitlyNull())
		{
			auto* Prop = SourceWeapon.Get();
			if (!Prop || !Weapon.IsValid() || !Weapon->IsRegistered() || Prop->GetAttachParent() != Source ||
				Prop->GetStaticMesh() != Weapon->GetStaticMesh()) { return false; }
			Weapon->SetRelativeTransform(Prop->GetRelativeTransform());
		}
		return true;
	}

	void FShowProxy::Stop()
	{
		if (auto* Owner = Actor.Get(); Owner && !Owner->IsActorBeingDestroyed()) { Owner->Destroy(); }
		Actor.Reset();
		Mesh.Reset();
		SourceWeapon.Reset();
		Weapon.Reset();
	}
}
