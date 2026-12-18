// Copyright DreamMoon. All Rights Reserved.

#include "DskSpaceRenderProbeScene.h"

#if DSK_WITH_REALM && DSK_WITH_STAGE
#include "Animation/AnimSequence.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#include "ShaderCompiler.h"
#endif

namespace UE::DreamSkill::Tests::RealmProbe
{
	FScenery::~FScenery()
	{
		if (Mount) { FPackageName::UnRegisterMountPoint(Mount); }
	}

	bool FScenery::Load(FString& Error)
	{
		const FString Root = TEXT("/Game/Characters/");
		if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
		{
			const FString Content = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
			if (FPaths::DirectoryExists(Content)) { Mount = FPackageName::RegisterMountPoint(Root, Content); }
			if (!Mount) { Error = TEXT("UE template Characters content unavailable."); return false; }
		}
		Cube.Reset(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
		Tower.Reset(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")));
		Cone.Reset(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone")));
		Sphere.Reset(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")));
		Stone.Reset(LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")));
		Light.Reset(LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial")));
		Manny.Reset(LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple")));
		Idle.Reset(LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle")));
		Attack.Reset(LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_ChargedAttack.MM_ChargedAttack")));
		if (!Cube || !Tower || !Cone || !Sphere || !Stone || !Light || !Manny || !Idle || !Attack)
		{
			Error = TEXT("Manny, idle, charged attack, basic shapes or emissive material unavailable.");
			return false;
		}
#if WITH_EDITOR
		FAssetCompilingManager::Get().FinishAllCompilation();
		Stone->EnsureIsComplete();
		Light->EnsureIsComplete();
#endif
		return true;
	}

	static UMaterialInstanceDynamic* Paint(UObject* Owner, UMaterialInterface* Parent, FLinearColor Tint)
	{
		auto* Material = UMaterialInstanceDynamic::Create(Parent, Owner);
		Material->SetVectorParameterValue(TEXT("Color"), Tint);
		return Material;
	}

	// The camera script looks toward local -Y, with the cast origin at the character's feet.
	AActor* FScenery::Build(UWorld& World, bool bRealm) const
	{
		auto* Stage = World.SpawnActor<AActor>();
		if (!Stage) { return nullptr; }
		auto* Root = NewObject<USceneComponent>(Stage);
		Stage->SetRootComponent(Root);
		Root->RegisterComponent();
		Root->SetWorldLocation(bRealm ? FVector::ZeroVector : Ground);
		auto* Slate = Paint(Stage, Stone.Get(), bRealm ? FLinearColor(.013f, .016f, .08f) : FLinearColor(.26f, .15f, .085f));
		auto* Ivory = Paint(Stage, Stone.Get(), {.9f, .72f, .42f});
		auto* Gold = Paint(Stage, Light.Get(), {2.6f, 1.12f, .21f});
		auto* Cyan = Paint(Stage, Light.Get(), {.08f, 1.7f, 6.f});
		auto* Violet = Paint(Stage, Light.Get(), {1.8f, .16f, 5.2f});
		auto* White = Paint(Stage, Light.Get(), {4.f, 5.f, 8.f});
		auto Shape = [&](UStaticMesh* Mesh, UMaterialInterface* Mat, FVector At, FVector Size, FQuat Rotation = FQuat::Identity)
		{
			auto* Part = NewObject<UStaticMeshComponent>(Stage);
			Part->SetMobility(EComponentMobility::Movable);
			Part->SetupAttachment(Root);
			Part->SetStaticMesh(Mesh);
			Part->SetMaterial(0, Mat);
			Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Part->SetCanEverAffectNavigation(false);
			Part->SetCastShadow(!bRealm && Mat != Gold);
			Part->SetRelativeTransform(FTransform(Rotation, At, Size * .01));
			Part->RegisterComponent();
		};
		auto Segment = [&](UMaterialInterface* Mat, FVector A, FVector B, double Width)
		{
			Shape(Cube.Get(), Mat, (A+B)*.5, FVector((B-A).Size() + .05, Width, Width),
				FQuat::FindBetweenNormals(FVector::ForwardVector, (B-A).GetSafeNormal()));
		};
		auto Ring = [&](UMaterialInterface* Mat, FVector Pivot, FVector X, FVector Y, double Width, int32 N, double Fill)
		{
			auto Point = [&](double T) { return Pivot + X*FMath::Cos(T) + Y*FMath::Sin(T); };
			for (int32 I = 0; I < N; ++I)
			{
				Segment(Mat, Point(UE_TWO_PI*I/N), Point(UE_TWO_PI*(I+Fill)/N), Width);
			}
		};
		auto Lamp = [&](FVector At, FLinearColor Color, float Power)
		{
			auto* LightComponent = NewObject<UPointLightComponent>(Stage);
			LightComponent->SetMobility(EComponentMobility::Movable);
			LightComponent->SetupAttachment(Root);
			LightComponent->SetRelativeLocation(At);
			LightComponent->SetCastShadows(false);
			LightComponent->SetLightColor(Color);
			LightComponent->SetIntensity(Power);
			LightComponent->SetAttenuationRadius(640);
			LightComponent->RegisterComponent();
		};
		auto* Sun = NewObject<UDirectionalLightComponent>(Stage);
		Sun->SetMobility(EComponentMobility::Movable);
		Sun->SetupAttachment(Root);
		Sun->SetRelativeRotation(FRotator(-36, -66, 0));
		Sun->SetIntensity(bRealm ? 7.f : 4.5f);
		Sun->SetLightColor(bRealm ? FLinearColor(.66f, .78f, 1.f) : FLinearColor(1.f, .83f, .68f));
		Sun->RegisterComponent();
		FRandomStream Random(4617);
		if (!bRealm)
		{
			// Sunlit stone arena with radial inlay, open colonnade and distant amber silhouettes.
			auto* Sky = Paint(Stage, Light.Get(), {.82f, .42f, .19f});
			auto* Horizon = Paint(Stage, Light.Get(), {.42f, .18f, .075f});
			Shape(Cube.Get(), Sky, {0, -2400, 1000}, {24000, 80, 5400});
			Shape(Sphere.Get(), Gold, {680,-1750,335}, FVector(320));
			Shape(Cube.Get(), Slate, {0,0,-35}, {12000,12000,60});
			Shape(Tower.Get(), Ivory, {0,0,-3}, {535,535,6});
			Shape(Tower.Get(), Slate, {0,0,-1.9}, {480,480,4});
			for (int32 I = 0; I < 42; ++I)
			{
				const double Height = Random.FRandRange(80.f, 410.f);
				Shape(Cube.Get(), Horizon, {(I-21)*151., -1550., Height*.5-30.}, {157,230,Height});
			}
			for (int32 I = 0; I < 13; ++I)
			{
				const double Arc = UE_PI * I / 12.;
				const FVector Foot(515*FMath::Cos(Arc), -550*FMath::Sin(Arc), 0.);
				Shape(Tower.Get(), Ivory, Foot+FVector(0,0,156), {54,54,322});
				for (const int32 Z : {12,290,320}) { Shape(Tower.Get(), Slate, Foot+FVector(0,0,Z), {71,71,24}); }
				Shape(Tower.Get(), Gold, Foot+FVector(0,0,267), {56,56,6});
			}
			Ring(Gold, {0,0,.8}, {183,0,0}, {0,183,0}, 1.2, 64, .94);
			Lamp({150,-210,200}, {1.f,.45f,.14f}, 7000);
		}
		else
		{
			// Two independent celestial shells: a crescent and ecliptic in the distance,
			// a luminous orbit and fragments close enough to show parallax between shots.
			auto* Night = Paint(Stage, Light.Get(), {.012f, .018f, .15f});
			auto* Dusk = Paint(Stage, Light.Get(), {.085f, .026f, .27f});
			auto* Moon = Paint(Stage, Light.Get(), {.35f, .46f, 2.f});
			Shape(Cube.Get(), Night, {0,-2400,150}, {24000,50,6800});
			const FVector Planet(386,-680,204);
			Shape(Sphere.Get(), Moon, Planet, FVector(452));
			Shape(Sphere.Get(), Dusk, Planet+FVector(-53,56,32), FVector(440));
			Ring(Cyan, Planet, {367,0,110}, {0,185,51}, 2.8, 86, 1);
			Ring(Violet, Planet, {395,0,118}, {0,195,54}, 1.3, 72, .82);
			for (int32 I = 0; I < 510; ++I)
			{
				const double Radius = Random.FRandRange(790.f, 1580.f);
				const double Azimuth = Random.FRandRange(-1.45f, 1.45f);
				const FVector Point(FMath::Sin(Azimuth)*Radius, -FMath::Cos(Azimuth)*Radius,
					Random.FRandRange(-280.f, 640.f));
				auto* Hue = I%6 == 0 ? Violet : I%3 == 0 ? Cyan : White;
				const double Dot = Random.FRandRange(1.6f, 5.f);
				Shape(Cube.Get(), Hue, Point, FVector(Dot), FRotator(0, 0, 45).Quaternion());
				if (I%11 == 0)
				{
					Shape(Cube.Get(), Hue, Point, {30,1.7,1.7});
					Shape(Cube.Get(), Hue, Point, {1.7,1.7,46});
				}
			}
			Ring(Violet, {0,-182,133}, {257,0,-72}, {0,115,153}, 1.4, 96, 1);
			Ring(Cyan, {0,-182,133}, {268,0,-75}, {0,119,159}, .9, 96, .80);
			Shape(Tower.Get(), Slate, {0,0,-10}, {425,425,20});
			Ring(Cyan, {0,0,1}, {145,0,0}, {0,145,0}, 1.5, 64, 1);
			Ring(Violet, {0,0,1}, {170,0,0}, {0,170,0}, 3, 48, .82);
			for (int32 I = 0; I < 23; ++I)
			{
				const double Arc = (I+.5)*UE_PI/23.;
				const FVector P(275*FMath::Cos(Arc), -286*FMath::Sin(Arc)-125, Random.FRandRange(25.f,265.f));
				Shape(Cube.Get(), I%3 ? Dusk : Moon, P, {11,11,22}, FRotator(32,I*43.,45).Quaternion());
			}
			Lamp({-120,-115,190}, {.05f,.37f,1.f}, 17500);
			Lamp({145,-135,120}, {.54f,.08f,1.f}, 16000);
		}
		return Stage;
	}

	void FScenery::Pose(int32 TimeMs)
	{
		if (!Body.IsValid()) { return; }
		const bool bStrike = TimeMs >= 1200;
		auto* Clip = bStrike ? Attack.Get() : Idle.Get();
		if (Playing.Get() != Clip) { Body->SetAnimation(Clip); Playing = Clip; }
		// Continue the same attack through the return and impact. Let its own recovery reach the final pose.
		const double Phase = !bStrike ? .35 : TimeMs <= 2800 ? .20 + .36 * (TimeMs - 1200) / 1550.
			: FMath::Lerp(.20 + .36 * 1600. / 1550., 1., FMath::SmoothStep(2800., 3600., double(TimeMs)));
		Body->SetPosition(float(Phase * Clip->GetPlayLength()), false);
		Body->TickAnimation(0, false);
		Body->RefreshBoneTransforms();
		Body->UpdateChildTransforms();
	}

	bool FScenery::Dress(AActor& Fighter, FString& Error)
	{
		Playing.Reset();
		Body = NewObject<USkeletalMeshComponent>(&Fighter);
		Fighter.SetRootComponent(Body.Get());
		Body->SetDisablePostProcessBlueprint(true);
		Body->SetSkeletalMesh(Manny.Get());
		Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Body->SetWorldLocation(Ground);
		Body->RegisterComponent();
		Body->SetAnimationMode(EAnimationMode::AnimationSingleNode);
		Body->SetComponentTickEnabled(false);
		Pose(0);
		for (int32 I = 0; I < Body->GetNumMaterials(); ++I)
		{
			auto* Parent = Body->GetMaterial(I);
			if (!Parent || !Parent->CheckMaterialUsage(MATUSAGE_SkeletalMesh)) { Error = TEXT("Unsupported mannequin material."); return false; }
#if WITH_EDITOR
			Parent->EnsureIsComplete();
#endif
			auto* Tint = Body->CreateDynamicMaterialInstance(I);
			if (!Tint) { Error = TEXT("Cannot tint Manny."); return false; }
			Tint->SetVectorParameterValue(TEXT("Paint Tint"), FLinearColor(.035f,.96f,.36f));
		}
		const FName Hand = TEXT("hand_r");
		if (!Body->DoesSocketExist(Hand)) { Error = TEXT("Manny hand_r missing."); return false; }
		Weapon = NewObject<UStaticMeshComponent>(&Fighter);
		Weapon->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Weapon->SetStaticMesh(Cone.Get());
		Weapon->SetupAttachment(Body.Get(), Hand);
		Weapon->SetMaterial(0, Paint(&Fighter, Light.Get(), {3.5f,.006f,.001f}));
		Weapon->RegisterComponent();
		const FRotator Tilt(18, 0, -10);
		const FVector Pos = Body->GetSocketLocation(Hand) + Tilt.RotateVector(FVector(0,0,40));
		Weapon->SetWorldTransform(FTransform(Tilt, Pos, FVector(.105,.105,.98)));
#if WITH_EDITOR
		UMaterialInterface::SubmitRemainingJobsForWorld(Fighter.GetWorld());
		if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
#endif
		return true;
	}
}
#endif
