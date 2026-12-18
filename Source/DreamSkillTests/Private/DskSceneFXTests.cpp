// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSceneFX.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "Components/PointLightComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstanceController.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"

namespace UE::DreamSkill::Tests::SceneFX
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskSceneLights, "DreamSkill.Presentation.SceneFX.Lights",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskSceneLights::RunTest(const FString& Parameters)
	{
		FTestWorldWrapper World;
		if (!TestTrue(TEXT("Battlefield"), World.CreateTestWorld(EWorldType::Game))) { return false; }
		auto* Actor = World.GetTestWorld()->SpawnActor<AActor>();
		if (!TestNotNull(TEXT("Actor"), Actor)) { return false; }
		auto* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root);
		Root->RegisterComponent();
		Root->SetWorldLocationAndRotation(FVector(100, 50, 30), FRotator(0, 45, 0));
		auto* Original = NewObject<UPointLightComponent>(Actor);
		Original->SetMobility(EComponentMobility::Movable);
		Original->SetupAttachment(Root);
		Original->SetIntensity(60.f);
		Original->RegisterComponent();

		FDreamSkillEffect Fill;
		Fill.Id = TEXT("Fill");
		Fill.Kind = EDreamSkillEffectKind::Light;
		Fill.Parameter = TEXT("Rim");
		Fill.StartMs = 100;
		Fill.EndMs = 600;
		Fill.FadeInMs = 100;
		Fill.FadeOutMs = 200;
		Fill.Strength = 300.f;
		Fill.Radius = 350.f;
		Fill.Color = FLinearColor::Blue;
		Fill.Offset = FVector(-100, 50, 120);
		auto Point = Fill;
		Point.Id = TEXT("Arena");
		Point.Parameter = TEXT("Point");
		Point.StartMs = 250;
		auto Missing = Fill;
		Missing.Id = TEXT("Lost");
		Missing.Socket = TEXT("MissingBone");
		const TArray<FDreamSkillEffect> Selection{ Fill, Point, Fill, Missing };
		{
			FDreamSkillSceneFX Player;
			Player.Apply(Actor, Selection, 99, {});
			TestEqual(TEXT("Before start"), Player.Num(), 0);
			Player.Apply(Actor, Selection, 100, {});
			auto* Spot = Actor->FindComponentByClass<USpotLightComponent>();
			if (!TestNotNull(TEXT("Rim light"), Spot)) { return false; }
			TestTrue(TEXT("Deduplicated start and missing socket rejected"), Player.Lights() == 1 && Spot->Intensity == 0.f);
			Player.Apply(Actor, Selection, 150, {});
			TestTrue(TEXT("Local fill envelope"), Spot->Intensity == 150.f && Spot->AttenuationRadius == 350.f
				&& Spot->GetLightColor().Equals(FLinearColor::Blue) && !Spot->CastShadows && Spot->HasAnyFlags(RF_Transient));
			TestTrue(TEXT("Cone aims at actor"), Spot->GetComponentLocation().Equals(Root->GetComponentTransform().TransformPosition(Fill.Offset))
				&& Spot->GetForwardVector().Equals((Root->GetComponentLocation() - Spot->GetComponentLocation()).GetSafeNormal(), .001));
			Player.Apply(Actor, Selection, 300, {});
			TestTrue(TEXT("Point and rim overlap"), Player.Num() == 2 && Spot->Intensity == 300.f && Player.Particles() == 0);
			Player.Apply(Actor, Selection, 550, {});
			TestEqual(TEXT("Fade out"), Spot->Intensity, 75.f);
			Player.Apply(Actor, Selection, 600, {});
			TestTrue(TEXT("Exclusive end"), Player.Num() == 0 && !Spot->IsRegistered());
			Player.Apply(Actor, Selection, 300, {});
			Player.Apply(nullptr, Selection, 301, {});
			TestEqual(TEXT("Lost actor"), Player.Num(), 0);
			Player.Apply(Actor, Selection, 300, {});
		}
		TestTrue(TEXT("Destructor preserved the existing light"), Original->IsRegistered() && Original->Intensity == 60.f
			&& Root->GetAttachChildren().Num() == 1 && Root->GetAttachChildren()[0] == Original);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskSceneNiagara, "DreamSkill.Presentation.SceneFX.Niagara",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskSceneNiagara::RunTest(const FString& Parameters)
	{
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		const FString Root = TEXT("/Game/Characters/");
		if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
		{
			const FString Content = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
			if (FPaths::DirectoryExists(Content)) { Mount = FPackageName::RegisterMountPoint(Root, Content); }
			if (!TestTrue(TEXT("Template characters available"), Mount.IsValid())) { return false; }
		}
		ON_SCOPE_EXIT { if (Mount) { FPackageName::UnRegisterMountPoint(Mount); } };
		auto* Manny = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
		auto* Blade = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
		auto* Burst = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Systems/RadialBurst.RadialBurst"));
		auto* Trails = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Systems/AttributeReaderTrails.AttributeReaderTrails"));
		if (!TestTrue(TEXT("Proxy meshes and Niagara templates"), Manny && Blade && Burst && Trails)) { return false; }
		UObject* Resources[] = { Manny, Blade, Burst, Trails };
		FAssetCompilingManager::Get().FinishCompilationForObjects(Resources);
		const bool bDirty = Burst->GetPackage()->IsDirty();

		FTestWorldWrapper World;
		if (!TestTrue(TEXT("Manual presentation world"), World.CreateTestWorld(EWorldType::GamePreview))) { return false; }
		auto* Actor = World.GetTestWorld()->SpawnActor<AActor>();
		if (!TestNotNull(TEXT("Proxy"), Actor)) { return false; }
		auto* Body = NewObject<UPoseableMeshComponent>(Actor);
		Actor->SetRootComponent(Body);
		Body->SetSkinnedAssetAndUpdate(Manny);
		Body->RegisterComponent();
		Body->RefreshBoneTransforms();
		auto* Weapon = NewObject<UStaticMeshComponent>(Actor);
		Weapon->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Weapon->SetStaticMesh(Blade);
		Weapon->SetupAttachment(Body, TEXT("hand_r"));
		Weapon->SetRelativeScale3D(FVector(.1, .1, 1.));
		Weapon->RegisterComponent();

		FDreamSkillEffect FX;
		FX.Id = TEXT("Flash");
		FX.Asset = TEXT("NS_Burst");
		FX.Socket = TEXT("hand_r");
		FX.StartMs = 100;
		FX.EndMs = 800;
		FX.Rate = 2.f;
		TMap<FName, TObjectPtr<UObject>> Assets;
		FDreamSkillSceneFX Player;
		Assets.Add(FX.Asset, Blade);
		Player.Apply(Actor, { FX }, 175, Assets);
		TestEqual(TEXT("Wrong asset type"), Player.Num(), 0);
		Assets.Add(FX.Asset, Burst);
		// Retry the same timestamp to service bounded, deferred simulation on slower machines.
		for (int32 I = 0; I < 32; ++I) { Player.Apply(Actor, { FX }, 175, Assets); }
		auto* NS = Actor->FindComponentByClass<UNiagaraComponent>();
		if (!TestNotNull(TEXT("Hand effect"), NS)) { return false; }
		TestTrue(TEXT("Manual clock at twice speed"), NS->GetForceSolo() && !NS->IsComponentTickEnabled()
			&& NS->GetAttachParent() == Body && NS->GetAttachSocketName() == FX.Socket && Player.Particles() == 1
			&& NS->GetComponentLocation().Equals(Body->GetSocketLocation(FX.Socket)) && FMath::IsNearlyEqual(NS->GetDesiredAge(), .15f));
		if (FApp::CanEverRender() && NS->IsWorldReadyToRun())
		{
			const auto Controller = NS->GetSystemInstanceController();
			if (!TestTrue(TEXT("Live simulation"), Controller && Controller->IsValid())) { return false; }
			TestEqual(TEXT("Simulation follows absolute time without a world tick"), Controller->GetAge(), .15f, .001f);
			auto* Solo = Controller->GetSoloSystemInstance();
			if (!TestNotNull(TEXT("Independent Niagara system"), Solo)) { return false; }
			int32 Count = 0;
			for (const auto& Emitter : Solo->GetEmitters()) { Count += Emitter->GetNumParticles(); }
			TestTrue(TEXT("Real burst particles"), Count > 0);
			AddInfo(FString::Printf(TEXT("RadialBurst at 150 ms emitted %d live particles."), Count));
		}
		else { AddInfo(TEXT("No Niagara render backend. Live particle assertions skipped.")); }
		Player.Apply(Actor, { FX }, 125, Assets);
		TestEqual(TEXT("Rewind"), NS->GetDesiredAge(), .05f, .0001f);
		FX.Socket = TEXT("Weapon");
		FX.Offset = FVector(0, 0, 50);
		Assets.Add(FX.Asset, Trails);
		Player.Apply(Actor, { FX }, 130, Assets);
		auto* Trail = Actor->FindComponentByClass<UNiagaraComponent>();
		if (!TestNotNull(TEXT("Weapon trail"), Trail)) { return false; }
		TestTrue(TEXT("Replacement retires previous system"), !NS->IsRegistered() && Trail->GetAsset() == Trails
			&& Trail->GetAttachParent() == Weapon && Trail->GetComponentScale().Equals(FVector::OneVector));
		for (int32 Step = 1; Step <= 10; ++Step)
		{
			Weapon->SetRelativeLocation(FVector(Step * 8, 0, Step * 2));
			Player.Apply(Actor, { FX }, 130 + Step * 10, Assets);
			TestTrue(TEXT("Weapon tip follows continuous samples on the same system"), Trail->IsRegistered()
				&& Player.Num() == 1 && Trail->GetComponentLocation().Equals(Weapon->GetComponentTransform().TransformPosition(FX.Offset)));
		}
		Weapon->DestroyComponent();
		Player.Apply(Actor, { FX }, 240, Assets);
		TestTrue(TEXT("Weapon loss removes trail"), !Trail->IsRegistered() && Player.Num() == 0);
		FX.Socket = TEXT("hand_r");
		Player.Apply(Actor, { FX }, 250, Assets);
		Player.Apply(Actor, { FX }, 260, {});
		TestEqual(TEXT("Unbound asset releases the component"), Player.Num(), 0);
		Player.Apply(Actor, { FX }, 270, Assets);
		Player.Stop();
		Player.Stop();
		TestTrue(TEXT("Stopped all children, preserved source"), Body->GetAttachChildren().IsEmpty()
			&& Player.Num() == 0 && Burst->GetPackage()->IsDirty() == bDirty);
		return !HasAnyErrors();
	}
}
#endif
