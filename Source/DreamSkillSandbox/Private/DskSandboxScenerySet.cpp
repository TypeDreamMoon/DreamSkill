// Copyright DreamMoon. All Rights Reserved.

#include "DskSandboxScenerySet.h"

#include "DreamSkillSandboxTypes.h"
#include "Components/BoxComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#endif

namespace UE::DreamSkill::Sandbox
{
	static UMaterialInterface* Paint(UObject* Owner, UMaterialInterface* Base, FLinearColor Tint)
	{
		auto* Mat = UMaterialInstanceDynamic::Create(Base, Owner);
		Mat->SetVectorParameterValue(TEXT("Color"), Tint);
		return Mat;
	}

	UMaterialInterface* FScenerySet::Neon(UObject* Owner, FLinearColor Tint) const
	{
		return Paint(Owner, Glow.Get(), Tint);
	}

	// Keep the physics shapes independent of the decorative meshes and their LODs.
	static void Solid(AActor* Stage, FVector Center, FVector Extent)
	{
		auto* Box = NewObject<UBoxComponent>(Stage);
		Box->SetupAttachment(Stage->GetRootComponent());
		Box->SetRelativeLocation(Center);
		Box->InitBoxExtent(Extent);
		Box->SetCanEverAffectNavigation(false);
		Box->SetGenerateOverlapEvents(false);
		Box->SetCollisionObjectType(ECC_WorldStatic);
		Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Box->SetCollisionResponseToAllChannels(ECR_Block);
		Box->RegisterComponent();
	}

	struct FSetBuilder
	{
		AActor* Stage;
		UStaticMesh* Cube;
		UStaticMesh* Drum;
		UStaticMesh* Sphere;
		UMaterialInterface* Stone;
		UMaterialInterface* Glow;

		UMaterialInterface* Matte(FLinearColor Tint) const { return Paint(Stage, Stone, Tint); }
		UMaterialInterface* Neon(FLinearColor Tint) const { return Paint(Stage, Glow, Tint); }

		void Shape(UStaticMesh* Mesh, UMaterialInterface* Mat, FVector At, FVector Size, FQuat Rotation = FQuat::Identity)
		{
			auto Setup = [&](UStaticMeshComponent* Part)
			{
				Part->SetupAttachment(Stage->GetRootComponent());
				Part->SetMobility(EComponentMobility::Movable);
				Part->SetStaticMesh(Mesh);
				Part->SetMaterial(0, Mat);
				Part->SetCastShadow(Mat->GetMaterial() == Stone->GetMaterial());
				Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Part->SetCanEverAffectNavigation(false);
			};
			const FTransform Pose(Rotation, At, Size * .01);
			// Never ask the editor to change usage flags on installed engine materials.
			if (Mat->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes))
			{
				auto*& Group = Groups.FindOrAdd(MakeTuple(Mesh, Mat));
				if (!Group)
				{
					Group = NewObject<UInstancedStaticMeshComponent>(Stage);
					Setup(Group);
				}
				Group->AddInstance(Pose);
			}
			else
			{
				auto* Part = NewObject<UStaticMeshComponent>(Stage);
				Setup(Part);
				Part->SetRelativeTransform(Pose);
				Part->RegisterComponent();
			}
		}

		void Beam(UMaterialInterface* Mat, FVector A, FVector B, double Width)
		{
			Shape(Cube, Mat, (A+B)*.5, {(B-A).Size()+.03,Width,Width},
				FQuat::FindBetweenNormals(FVector::ForwardVector, (B-A).GetSafeNormal()));
		}

		void Orbit(UMaterialInterface* Mat, FVector Center, FVector X, FVector Y, double Width, int32 Count, double Fill)
		{
			auto Point = [&](double T) { return Center + X*FMath::Cos(T) + Y*FMath::Sin(T); };
			for (int32 I = 0; I < Count; ++I)
			{
				Beam(Mat, Point(UE_TWO_PI*I/Count), Point(UE_TWO_PI*(I+Fill)/Count), Width);
			}
		}

		void Sun(FRotator Angle, FLinearColor Tint, float Intensity)
		{
			auto* Light = NewObject<UDirectionalLightComponent>(Stage);
			Light->SetupAttachment(Stage->GetRootComponent());
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetRelativeRotation(Angle);
			Light->SetLightColor(Tint);
			Light->SetIntensity(Intensity);
			Light->RegisterComponent();
		}

		void Lamp(FVector At, FLinearColor Tint, float Power)
		{
			auto* Light = NewObject<UPointLightComponent>(Stage);
			Light->SetupAttachment(Stage->GetRootComponent());
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetRelativeLocation(At);
			Light->SetLightColor(Tint);
			Light->SetIntensity(Power);
			Light->SetCastShadows(false);
			Light->SetAttenuationRadius(820.f);
			Light->RegisterComponent();
		}

		void Skyline(UMaterialInterface* Sky, UMaterialInterface* Horizon)
		{
			FRandomStream Random(4617);
			for (double Sign : {-1.,1.})
			{
				Shape(Cube, Sky, {0,Sign*3500,800}, {7100,60,4000});
				Shape(Cube, Sky, {Sign*3500,0,800}, {60,7100,4000});
				for (int32 I = -16; I <= 16; ++I)
				{
					const double Height = Random.FRandRange(115.f,480.f);
					Shape(Cube, Horizon, {I*180., Sign*2720, Height*.5-30}, {185,215,Height});
				}
			}
			Shape(Cube, Sky, {0,0,2760}, {7100,7100,60});
		}

		void Court();
		void Barricade();
		void Ocean();

		TMap<TPair<UStaticMesh*, UMaterialInterface*>, UInstancedStaticMeshComponent*> Groups;
	};

	void FSetBuilder::Court()
	{
		// A glazed sundial below twin galleries. Leave both camera approaches open.
		auto* Sand = Matte({.65f,.39f,.22f});
		auto* Slate = Matte({.12f,.075f,.065f});
		auto* Ivory = Matte({.96f,.78f,.47f});
		auto* Gold = Neon({2.15f,.90f,.19f});
		auto* Sky = Neon({.96f,.52f,.29f});
		auto* Horizon = Neon({.44f,.20f,.115f});
		Skyline(Sky, Horizon);
		Shape(Sphere, Gold, {1030,2490,580}, FVector(415));
		Shape(Cube, Slate, {0,0,-40}, {12000,12000,78});
		const FVector Center(85,0,0);
		Shape(Drum, Ivory, Center+FVector(0,0,-8.6), {1440,1440,16});
		Shape(Drum, Sand, Center+FVector(0,0,-6.4), {1380,1380,12});
		Shape(Drum, Slate, Center+FVector(0,0,-4.2), {860,860,8});
		Shape(Drum, Sand, Center+FVector(0,0,-2), {844,844,4});
		Orbit(Ivory, Center, {310,0,0}, {0,310,0}, 1.6, 96, 1);
		Orbit(Gold, Center, {205,0,0}, {0,205,0}, 1.1, 64, .95);
		for (int32 I = 0; I < 48; ++I)
		{
			const double Angle = I*UE_TWO_PI/48.;
			const FVector Ray(FMath::Cos(Angle),FMath::Sin(Angle),0);
			Beam(I % 4 ? Ivory : Gold, Center+Ray*312, Center+Ray*(I%4 ? 324 : 366), 1.4);
		}
		for (double Side : {-1.,1.})
		{
			for (int32 I = -6; I <= 6; ++I)
			{
				const FVector Base(I*235.,Side*1260,0);
				Shape(Drum, Ivory, Base+FVector(0,0,210), {76,76,420});
				for (double Z : {20.,370.,410.}) { Shape(Drum, Sand, Base+FVector(0,0,Z), {100,100,35}); }
				Shape(Drum, Gold, Base+FVector(0,0,336), {79,79,8});
				if (I%2)
				{
					Shape(Cube, Slate, Base+FVector(0,-Side*46,265), {78,4,182});
					Shape(Cube, Gold, Base+FVector(0,-Side*49,222), {35,3,35}, FRotator(45,0,0).Quaternion());
				}
			}
			Shape(Cube, Ivory, {0,Side*1260,440}, {3040,135,42});
			Shape(Cube, Sand, {0,Side*1260,470}, {3090,160,18});
		}
		Sun({-42,58,0}, {1.f,.86f,.69f}, 5.6f);
		Lamp({190,210,220}, {.26f,.59f,1.f}, 9400);
		Lamp({-135,-230,200}, {1.f,.68f,.32f}, 5100);
	}

	void FSetBuilder::Barricade()
	{
		// The striped orange floodgate coincides with the query box, including its end caps.
		auto* Deck = Matte({.08f,.12f,.17f});
		auto* Steel = Matte({.17f,.29f,.37f});
		auto* Black = Matte({.025f,.035f,.052f});
		auto* Orange = Matte({.94f,.205f,.035f});
		auto* Amber = Neon({3.8f,.81f,.07f});
		auto* Ice = Neon({.31f,1.68f,2.65f});
		Skyline(Neon({.16f,.37f,.60f}), Neon({.057f,.125f,.193f}));
		Shape(Cube, Deck, {0,0,-32}, {12000,12000,64});
		for (double Side : {-1.,1.})
		{
			Shape(Cube, Steel, {0,Side*315,.03}, {2700,19,.1});
			Shape(Cube, Ice, {0,Side*320,.1}, {2700,1.6,.1});
			for (int32 I = -8; I < 9; ++I)
			{
				Shape(Cube, Orange, {I*135.,Side*220,.06}, {83,5,.1});
				const FVector Foot(I*280.,Side*1410,0);
				const double Height = I%3 ? 265. : 450.;
				Shape(Cube, Steel, Foot+FVector(0,0,Height*.5), {274,278,Height});
				Shape(Cube, Black, Foot+FVector(0,-Side*140.,Height*.5), {248,5,Height-30});
				for (int32 J = -3; J <= 3; ++J)
				{
					Shape(Cube, Deck, Foot+FVector(J*35.,-Side*143.,Height*.5), {27,5,Height-38});
				}
				Shape(Cube, Ice, Foot+FVector(0,-Side*145.,Height-14), {127,5,6});
			}
			Shape(Cube, Black, {300,Side*191,115}, {40,18,230});
			Shape(Cube, Amber, {300,Side*199,196}, {38,3,13});
			Shape(Cube, Black, {300+Side*19,0,118}, {2,364,37});
			for (int32 I = -5; I <= 5; ++I)
			{
				Shape(Cube, Amber, {300+Side*20,I*32.,118}, {1,11,34}, FRotator(0,0,32).Quaternion());
			}
		}
		Shape(Cube, Orange, {300,0,115}, {38,364,230});
		for (double Z : {12.,218.}) { Shape(Cube, Steel, {300,0,Z}, {40,364,23}); }
		Sun({-38,37,0}, {.75f,.90f,1.f}, 6.5f);
		Lamp({205,134,165}, {1.f,.24f,.055f}, 8500);
		Lamp({-94,-230,215}, {.22f,.63f,1.f}, 10800);
	}

	void FSetBuilder::Ocean()
	{
		// Starfall looks across -Y. Keep the far crescent and the nearer orbital arcs on
		// separate shells so that the dolly and return shots reveal their depth.
		auto* Night = Neon({.012f,.018f,.15f});
		auto* Dusk = Neon({.085f,.026f,.27f});
		auto* Moon = Neon({.35f,.46f,2.f});
		auto* Cyan = Neon({.08f,1.7f,6.f});
		auto* Violet = Neon({1.8f,.16f,5.2f});
		auto* White = Neon({4.f,5.f,8.f});
		Shape(Cube, Night, {0,-2400,150}, {24000,50,6800});
		Shape(Cube, Night, {0,0,-900}, {10000,10000,50});
		const FVector Planet(386,-680,204);
		Shape(Sphere, Moon, Planet, FVector(452));
		Shape(Sphere, Dusk, Planet+FVector(-53,56,32), FVector(440));
		Orbit(Cyan, Planet, {367,0,110}, {0,185,51}, 2.8, 86, 1);
		Orbit(Violet, Planet, {395,0,118}, {0,195,54}, 1.3, 72, .82);
		FRandomStream Random(4617);
		for (int32 I = 0; I < 510; ++I)
		{
			const double Radius = Random.FRandRange(790.f,1580.f);
			const double Angle = Random.FRandRange(-1.45f,1.45f);
			const FVector P(FMath::Sin(Angle)*Radius, -FMath::Cos(Angle)*Radius, Random.FRandRange(-280.f,640.f));
			auto* Hue = I%6 == 0 ? Violet : I%3 == 0 ? Cyan : White;
			Shape(Cube, Hue, P, FVector(Random.FRandRange(1.6f,5.f)), FRotator(0,0,45).Quaternion());
			if (I%11 == 0)
			{
				Shape(Cube, Hue, P, {30,1.7,1.7});
				Shape(Cube, Hue, P, {1.7,1.7,46});
			}
		}
		Orbit(Violet, {0,-182,133}, {257,0,-72}, {0,115,153}, 1.4, 96, 1);
		Orbit(Cyan, {0,-182,133}, {268,0,-75}, {0,119,159}, .9, 96, .80);
		Shape(Drum, Matte({.013f,.016f,.08f}), {0,0,-10}, {425,425,20});
		Orbit(Cyan, {0,0,1}, {145,0,0}, {0,145,0}, 1.5, 64, 1);
		Orbit(Violet, {0,0,1}, {170,0,0}, {0,170,0}, 3, 48, .82);
		for (int32 I = 0; I < 23; ++I)
		{
			const double Arc = (I+.5)*UE_PI/23.;
			const FVector P(275*FMath::Cos(Arc), -286*FMath::Sin(Arc)-125, Random.FRandRange(25.f,265.f));
			Shape(Cube, I%3 ? Dusk : Moon, P, {11,11,22}, FRotator(32,I*43.,45).Quaternion());
		}
		Sun({-36,-66,0}, {.66f,.78f,1.f}, 7.f);
		Lamp({-120,-115,190}, {.05f,.37f,1.f}, 17500);
		Lamp({145,-135,120}, {.54f,.08f,1.f}, 16000);
	}

	bool FScenerySet::Build(UWorld& World, EMap Map, bool bOcean, FString& Error)
	{
		auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		auto* Drum = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
		auto* Stone = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
		Sphere.Reset(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")));
		Blade.Reset(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone")));
		Glow.Reset(LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial")));
		if (!Cube || !Drum || !Stone || !Sphere || !Blade || !Glow)
		{
			Error = TEXT("Missing engine basic shapes or emissive material.");
			return false;
		}
#if WITH_EDITOR
		UObject* Objects[] = {Cube, Drum, Sphere.Get(), Blade.Get()};
		FAssetCompilingManager::Get().FinishCompilationForObjects(Objects);
		if (FApp::CanEverRender()) { Stone->EnsureIsComplete(); Glow->EnsureIsComplete(); }
#endif
		if (!bOcean && Map == EMap::Level) { return true; }
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Stage = World.SpawnActor<AActor>(Params);
		if (!Stage.IsValid()) { Error = TEXT("Cannot spawn sandbox scenery."); return false; }
		auto* Root = NewObject<USceneComponent>(Stage.Get());
		Stage->SetRootComponent(Root);
		Root->RegisterComponent();
		if (!bOcean)
		{
			Solid(Stage.Get(), {0,0,-32}, {6000,6000,32});
			if (Map == EMap::Barricade) { Solid(Stage.Get(), {300,0,115}, {20,200,115}); }
		}
		if (FApp::CanEverRender())
		{
			FSetBuilder Set{Stage.Get(), Cube, Drum, Sphere.Get(), Stone, Glow.Get(), {}};
			if (bOcean) { Set.Ocean(); }
			else if (Map == EMap::Court) { Set.Court(); }
			else { Set.Barricade(); }
			for (const auto& Group : Set.Groups) { Group.Value->RegisterComponent(); }
		}
		return true;
	}
}
