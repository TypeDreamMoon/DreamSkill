// Copyright DreamMoon. All Rights Reserved.

#include "DreamCourt.h"
#include "Components/BoxComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerStart.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"
#include "KismetProceduralMeshLibrary.h"
#include "ProceduralMeshComponent.h"

// EmissiveMeshMaterial does not have cooked instancing permutations.
// Merge the decorative boxes into one ordinary mesh per tint.
namespace UE::GlassCourt
{
	struct FShards
	{
		TArray<FVector> Points;
		TArray<int32> Indices;

		void Box(FVector Center, FVector Size, FRotator Rotation)
		{
			static const TPair<TArray<FVector>,TArray<int32>> Unit = []
			{
				TPair<TArray<FVector>,TArray<int32>> Data;
				TArray<FVector> Normals;
				TArray<FVector2D> UV;
				TArray<FProcMeshTangent> Tangents;
				UKismetProceduralMeshLibrary::GenerateBoxMesh(FVector(.5), Data.Key, Data.Value, Normals, UV, Tangents);
				return Data;
			}();
			const int32 Start = Points.Num();
			const FTransform Matrix(Rotation,Center,Size);
			for (const FVector& Point : Unit.Key) { Points.Add(Matrix.TransformPosition(Point)); }
			for (int32 Index : Unit.Value) { Indices.Add(Start+Index); }
		}
	};
}

ADreamCourtMode::ADreamCourtMode()
{
	DefaultPawnClass = ADreamCourtFighter::StaticClass();
	HUDClass = ADreamCourtHUD::StaticClass();
	PlayerControllerClass = ADreamCourtController::StaticClass();
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Box(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Ring(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Orb(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Neon(TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Stone(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	Block = Box.Object;
	Disc = Ring.Object;
	Globe = Orb.Object;
	Glow = Neon.Object;
	Matte = Stone.Object;
}

void ADreamCourtMode::InitGame(const FString& MapName, const FString& Options, FString& Error)
{
	Super::InitGame(MapName, Options, Error);
	if (!BuildFloor(*GetWorld(), false)) { Error = TEXT("Unable to build the Glass Court"); return; }
	GetWorld()->SpawnActor<APlayerStart>(FVector(-370, 0, 102), FRotator::ZeroRotator);
}

bool ADreamCourtMode::BuildFloor(UWorld& World, bool Stage)
{
	if (!Block || !Disc || !Globe || !Glow || !Matte) { return false; }
	auto* Hall = World.SpawnActor<AActor>();
	if (!Hall) { return false; }
	auto* Root = NewObject<USceneComponent>(Hall);
	Hall->SetRootComponent(Root);
	Root->RegisterComponent();
	TMap<UProceduralMeshComponent*, UE::GlassCourt::FShards> Batches;
	auto Surface = [this, Hall, Root, &Batches](UStaticMesh* Mesh, FLinearColor Color, bool Lit = true) -> UMeshComponent*
	{
		UMeshComponent* Batch;
		if (!Lit && Mesh==Block)
		{
			auto* Merged = NewObject<UProceduralMeshComponent>(Hall);
			Batches.Add(Merged);
			Batch = Merged;
		}
		else
		{
			auto* ShapeMesh = Lit ? NewObject<UInstancedStaticMeshComponent>(Hall) : NewObject<UStaticMeshComponent>(Hall);
			ShapeMesh->SetStaticMesh(Mesh);
			Batch = ShapeMesh;
		}
		Batch->SetupAttachment(Root);
		Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Batch->SetCanEverAffectNavigation(false);
		Batch->SetCastShadow(false);
		auto* Material = UMaterialInstanceDynamic::Create(Lit ? Matte.Get() : Glow.Get(), Hall);
		Material->SetVectorParameterValue(TEXT("Color"), Color);
		Batch->SetMaterial(0, Material);
		Batch->RegisterComponent();
		return Batch;
	};
	auto Shape = [&Batches](UMeshComponent* Batch, FVector At, FVector Cm, FRotator Rotation = FRotator::ZeroRotator)
	{
		if (auto* Merged = Cast<UProceduralMeshComponent>(Batch)) { Batches.FindChecked(Merged).Box(At,Cm,Rotation); }
		else if (auto* Instances = Cast<UInstancedStaticMeshComponent>(Batch)) { Instances->AddInstance(FTransform(Rotation, At, Cm * .01)); }
		else { Batch->SetRelativeTransform(FTransform(Rotation, At, Cm * .01)); }
	};
	auto Sun = [Root, Hall](FRotator Rotation, FLinearColor Color, float Strength)
	{
		auto* Light = NewObject<UDirectionalLightComponent>(Hall);
		Light->SetupAttachment(Root);
		Light->SetWorldRotation(Rotation);
		Light->SetIntensity(Strength);
		Light->SetLightColor(Color);
		Light->SetCastShadows(false);
		Light->RegisterComponent();
	};
	Sun(FRotator(-44,-138,0), FLinearColor(.84f,.93f,1), 4.8f);
	Sun(FRotator(-15,39,0), FLinearColor(.39f,.63f,1), 3.1f);
	auto* Dark = Surface(Block, FLinearColor(.023f,.044f,.083f));
	auto* Cyan = Surface(Block, FLinearColor(.035f,1.1f,2.7f), false);
	auto* Gold = Surface(Block, FLinearColor(3.8f,1.45f,.29f), false);
	auto* Pearl = Surface(Globe, FLinearColor(1.1f,.48f,.14f), false);
	auto* Onyx = Surface(Disc, FLinearColor(.032f,.056f,.096f), false);
	FRandomStream Random(457);
	const float Radius = Stage ? 920.f : 1510.f;
	Shape(Onyx, FVector(0,0,-52), FVector(2*Radius,2*Radius,104));
	for (int32 I = 0; I < 96; ++I)
	{
		const FRotator Rot(0, I*3.75f, 0);
		const FVector Out = Rot.Vector();
		for (const float R : {220.f, Radius*.54f, Radius-52})
		{
			Shape(I%8 ? Cyan : Gold, Out*R + FVector(0,0,.5), FVector(I%8?1.6:5, .063*R, .7), Rot);
		}
		if (I%4 == 0)
		{
			Shape(Dark, Out*(Radius*.5) + FVector(0,0,.2), FVector(Radius,2,.3), Rot);
			if (I==0 || I==4 || I==48) { continue; }
			const float H = Random.FRandRange(450, 1190);
			const FVector Base = Out*(Radius+145);
			Shape(Dark, Base+FVector(0,0,H*.5), FVector(88,114,H), Rot);
			Shape(I%12 ? Cyan : Gold, Base-Out*46+FVector(0,0,H*.5), FVector(3,4,H), Rot);
			Shape(Gold, Base+FVector(0,0,H), FVector(94,121,4), Rot);
		}
	}
	for (int32 I = 0; I < (Stage ? 3 : 1); ++I)
	{
		const FVector Center = Stage ? FVector(-390,0,180) : FVector(1970,0,530);
		for (int32 J = 0; J < 120; ++J)
		{
			const FRotator Arc(0,Stage ? I*27-22 : 0,J*3.f);
			const float R = Stage ? 280+79*I : 436.f;
			Shape(I==1 ? Gold : Cyan, Center+Arc.RotateVector(FVector(0,0,R)), FVector(3,.051*R,J%10?3:25), Arc);
		}
	}
	Shape(Pearl, Stage ? FVector(-520,0,232) : FVector(2260,420,600), FVector(Stage?332:510));
	for (int32 I=0; I < (Stage ? 500 : 200); ++I)
	{
		const FVector P = FRotator(0,Random.FRandRange(0,360),0).Vector()*Random.FRandRange(Stage?310.f:1490.f,2100.f);
		Shape(I%5 ? Cyan : Gold, P+FVector(0,0,Random.FRandRange(18,950)), FVector(2,2,Random.FRandRange(3,Stage?56:13)), FRotator(22,0,18));
	}
	for (auto& Batch : Batches)
	{
		Batch.Key->CreateMeshSection(0,Batch.Value.Points,Batch.Value.Indices,{},{},{},{},false);
	}
	if (!Stage)
	{
		auto Solid = [Hall,Root](FVector Pos, FVector Extent, FRotator Rotation)
		{
			auto* Wall = NewObject<UBoxComponent>(Hall);
			Wall->SetupAttachment(Root);
			Wall->SetRelativeLocationAndRotation(Pos, Rotation);
			Wall->InitBoxExtent(Extent);
			Wall->SetCanEverAffectNavigation(false);
			Wall->SetCollisionObjectType(ECC_WorldStatic);
			Wall->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
			Wall->SetCollisionResponseToAllChannels(ECR_Block);
			Wall->SetCollisionResponseToChannel(ECC_Camera,ECR_Ignore);
			Wall->RegisterComponent();
		};
		Solid(FVector(0,0,-60), FVector(1700,1700,60), FRotator::ZeroRotator);
		for (int32 I=0; I<24; ++I)
		{
			const FRotator Rot(0,I*15,0);
			Solid(Rot.Vector()*1430, FVector(32,205,900), Rot);
		}
	}
	return true;
}
