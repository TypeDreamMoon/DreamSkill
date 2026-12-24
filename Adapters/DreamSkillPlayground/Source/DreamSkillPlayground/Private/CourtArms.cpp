// Copyright DreamMoon. All Rights Reserved.

#include "CourtArms.h"
#include "CourtFinish.h"
#include "DreamCourt.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace UE::GlassCourt
{
	namespace ForgeMesh
	{
		enum EFinish { Steel, Gold, Ink, Glow, Count };
		struct FPlate
		{
			TArray<FVector> P, N;
			TArray<int32> Tri;
			void Face(FVector A,FVector B,FVector C,FVector Outside)
			{
				FVector Normal = (C-A)^(B-A);
				if (!Normal.Normalize()) { return; }
				if ((Normal|Outside)<0) { Swap(B,C); Normal=-Normal; }
				for (const auto& V : {A,B,C}) { Tri.Add(P.Add(V)); N.Add(Normal); }
			}
		};
		struct FBlade
		{
			FPlate Layers[Count];
			// Each ring is a faceted diamond with two contrasting bevels.
			void Section(EFinish A, EFinish B, FVector Bottom,FVector Top,double W0,double W1,double Depth)
			{
				auto Vertex = [&](FVector Origin, double Width, int32 I)
				{
					const int32 Sign = (I%4)<2 ? 1 : -1;
					return Origin + (I%2 ? FVector(0,Sign*Width,0) : FVector(Sign*Depth*Width,0,0));
				};
				for (int32 I=0;I<4;++I)
				{
					const FVector V0=Vertex(Bottom,W0,I), V1=Vertex(Bottom,W0,I+1);
					const FVector V2=Vertex(Top,W1,I+1), V3=Vertex(Top,W1,I);
					auto& Plate=Layers[I%2 ? B : A];
					const FVector Out=V0+V1+V2+V3-(Bottom+Top)*2;
					Plate.Face(V0,V1,V2,Out);
					Plate.Face(V0,V2,V3,Out);
				}
			}
			void Ring(EFinish M,double Z,double Length,double W)
			{
				Section(M,M,{0,0,Z},{0,0,Z+Length},W,W,1.);
			}
		};
	}

	void Forge(const ADreamCourtFighter& Fighter,UStaticMeshComponent& Grip)
	{
		static const FName Tag(TEXT("CourtWeapon"));
		if (!Fighter.Court || !Grip.GetOwner()) { return; }
		for (int32 I=Grip.GetAttachChildren().Num()-1; I>=0; --I)
		{
			const auto Child=Grip.GetAttachChildren()[I];
			if (Child && Child->ComponentHasTag(Tag)) { Child->DestroyComponent(); }
		}
		BuildWeapon({Fighter.Court->Glow.Get(), Fighter.Court->Matte.Get(), Fighter.bEnemy, Fighter.bLance}, Grip);
	}

	void BuildWeapon(const FCourtFinish& Finish, UStaticMeshComponent& Grip, TArray<USceneComponent*>* PreviewParts)
	{
		using namespace ForgeMesh;
		if (!Finish.Glow || !Finish.Matte) { return; }
		const bool Lance=Finish.bLance, Regent=Finish.bRegent;
		UObject* Outer = PreviewParts ? static_cast<UObject*>(&Grip) : Grip.GetOwner();
		auto* Part=NewObject<UProceduralMeshComponent>(Outer,NAME_None,RF_Transient);
		Part->ComponentTags.Add(TEXT("CourtWeapon"));
		Part->SetupAttachment(&Grip);
		Part->SetAbsolute(false,false,true);
		Part->SetCastShadow(false);
		Part->SetCanEverAffectNavigation(false);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		FBlade Weapon;
		const double Base=Lance ? -102 : -56;
		const double Collar=Lance ? 49 : -34;
		const double Tip=Lance ? 105 : 59;
		const double Width=Lance ? 6.4 : Regent ? 7.1 : 4.7;
		Weapon.Ring(Ink,Base,Collar-Base,1.63);
		Weapon.Ring(Gold,Base,2.6,2.);
		Weapon.Section(Gold,Steel,{0,0,Base},{0,0,Base-7},2.4,0,1.);
		for (int32 I=0;I<(Lance?11:5);++I) { Weapon.Ring(Gold,Base+4+I*(Lance?13.:3.5),.65,1.8); }
		if (Lance) { Weapon.Ring(Glow,22,14,1.72); }
		Weapon.Ring(Gold,Collar-2,4,3.15);
		const double Mid=Collar+(Tip-Collar)*(Lance?.43:.17);
		Weapon.Section(Ink,Gold,{0,0,Collar-2},{0,0,Mid},3.3,Width,.29);
		Weapon.Section(Steel,Gold,{0,0,Mid},{0,0,Tip},Width,0,.29);
		for (double Side : {-1.,1.})
		{
			// Split swept guard, gilded fins, and a narrow luminous fuller down each face.
			const FVector Elbow(0,Side*(Lance?7:11),Collar+4);
			Weapon.Section(Gold,Ink,{0,0,Collar-2},Elbow,3.2,2.5,.7);
			Weapon.Section(Glow,Gold,Elbow,{0,Side*(Lance?11:15),Collar+(Lance?22:11)},2.5,0,.48);
			Weapon.Section(Glow,Glow,{Side*1.25,0,Collar},{Side*Width*.3,0,Mid},.5,1,.42);
			Weapon.Section(Glow,Glow,{Side*Width*.3,0,Mid},{0,0,Tip+1},1,0,.42);
			Weapon.Section(Glow,Glow,{0,Side*Width,Mid},{0,0,Tip+1},.43,0,.86);
			if (Regent)
			{
				for (int32 I=0;I<3;++I)
				{
					const double Z=Mid+I*12;
					Weapon.Section(Ink,Glow,{0,Side*(Width-I-1),Z},{0,Side*(Width+5-I),Z+12},1.6,0,.65);
				}
			}
		}
		const FLinearColor Palette[Count] = {
			FLinearColor(.73f,.86f,1), FLinearColor(.81f,.46f,.12f), FLinearColor(.029f,.044f,.082f),
			Regent ? FLinearColor(3,.06f,.012f) : Lance ? FLinearColor(3,1.45f,.14f) : FLinearColor(.03f,1.7f,3.4f) };
		for (int32 I=0; I<Count; ++I)
		{
			const auto& L=Weapon.Layers[I];
			auto* Mat=UMaterialInstanceDynamic::Create(I==Glow?Finish.Glow:Finish.Matte,Part);
			Mat->SetVectorParameterValue(TEXT("Color"),Palette[I]);
			Part->CreateMeshSection(I,L.P,L.Tri,L.N,{},{},{},false);
			Part->SetMaterial(I,Mat);
		}
		if (PreviewParts)
		{
			Part->RegisterComponentWithWorld(Grip.GetWorld());
			PreviewParts->Add(Part);
		}
		else { Part->RegisterComponent(); }
	}
}
