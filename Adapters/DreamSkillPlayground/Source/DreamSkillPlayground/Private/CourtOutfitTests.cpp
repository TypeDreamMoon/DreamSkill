// Copyright DreamMoon. All Rights Reserved.

#include "CourtFinish.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Components/PoseableMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DreamSkillScenePreview.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "ProceduralMeshComponent.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"

namespace UE::GlassCourt::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCourtOutfitTest, "DreamSkill.Editor.PreviewProfile.OutfitLifetime",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

	bool FCourtOutfitTest::RunTest(const FString&)
	{
		auto* Manny = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
		auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		if (!TestTrue(TEXT("Glass Court template bodies and proxy"), Manny && Cube)) { return false; }
		FPreviewScene Scene(FPreviewScene::ConstructionValues().SetCreatePhysicsScene(false).SetTransactional(false));
		auto* Body = NewObject<UPoseableMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		auto* Grip = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Grip->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Body->SetSkinnedAssetAndUpdate(Manny);
		Grip->SetStaticMesh(Cube);
		Scene.AddComponent(Body, FTransform::Identity);
		Scene.AddComponent(Grip, FTransform(FQuat::Identity, FVector(1,2,3), FVector(.02,.07,1.12)));
		const auto Skin = Body->GetMaterial(0);
		const auto Coat = Grip->GetMaterial(0);
		const bool bMain = Grip->bRenderInMainPass, bDepth = Grip->bRenderInDepthPass;
		UE::DreamSkill::Editor::FSceneOutfit Clothes;
		Clothes.Sample(TEXT("CourtBlade"), Body, Grip, 100, true);
		if (!TestTrue(TEXT("One armor set and one weapon"), Clothes.Num() == 10 && Body->GetAttachChildren().Num() == 9 &&
			Grip->GetAttachChildren().Num() == 1)) { return false; }
		TWeakObjectPtr<USceneComponent> Helm(Body->GetAttachChildren()[0].Get()), Blade(Grip->GetAttachChildren()[0].Get());
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		if (!TestTrue(TEXT("The preview owns the attachments across GC"), Helm.IsValid() && Blade.IsValid() &&
			Helm->IsRegistered() && Blade->IsRegistered())) { return false; }
		Clothes.Sample(TEXT("CourtBlade"), Body, Grip, 2030, true);
		auto* Shell = Cast<UProceduralMeshComponent>(Helm.Get());
		TestTrue(TEXT("Transient local sections and absolute weapon scale"), Shell && Shell->GetOwner() == nullptr &&
			Shell->GetAttachSocketName() == TEXT("head") && Shell->HasAnyFlags(RF_Transient) &&
			Cast<UMaterialInstanceDynamic>(Shell->GetMaterial(0)) && Blade->GetComponentScale().Equals(FVector::OneVector));
		TestTrue(TEXT("No body or grip material overrides"), Skin == Body->GetMaterial(0) && Coat == Grip->GetMaterial(0) &&
			Body->OverrideMaterials.IsEmpty() && Grip->OverrideMaterials.IsEmpty());

		Grip->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")));
		Clothes.Sample(TEXT("CourtBlade"), Body, Grip, 230, false);
		TestTrue(TEXT("Custom weapon kept, old parts released"), Grip->GetStaticMesh() && Clothes.Num() == 9 &&
			!Helm.IsValid() && !Blade.IsValid() && Grip->GetAttachChildren().IsEmpty() &&
			bool(Grip->bRenderInMainPass) == bMain && bool(Grip->bRenderInDepthPass) == bDepth);
		Grip->SetStaticMesh(Cube);
		Clothes.Sample(TEXT("CourtLance"), Body, Grip, 0, false);
		TestTrue(TEXT("Manny is not the fitted Sol mesh"), Clothes.Num() == 0 && Body->GetAttachChildren().IsEmpty());
		Clothes.Sample(TEXT("CourtBlade"), Body, Grip, 0, false);
		TestEqual(TEXT("Original mesh can be dressed again"), Clothes.Num(), 10);
		Clothes.Reset();
		TestTrue(TEXT("No procedural children left"), Body->GetAttachChildren().IsEmpty() && Grip->GetAttachChildren().IsEmpty());
		return true;
	}
}
#endif
