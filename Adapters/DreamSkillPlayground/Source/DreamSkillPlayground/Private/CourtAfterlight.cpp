// Copyright DreamMoon. All Rights Reserved.

#include "CourtAfterlight.h"
#include "DreamCourt.h"
#include "Components/PointLightComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace UE::GlassCourt::Afterlight
{
	// The direction, lifetime and speed of each fragment are stable across
	// frame rates. Positions are recomputed from the action clock.
	struct FStrokes
	{
		TArray<FVector> P;
		TArray<int32> Tri;

		void Stroke(const FVector& A,const FVector& B,const FVector& Across)
		{
			const int32 N=P.Num();
			const FVector M=FMath::Lerp(A,B,.68);
			P.Append({A,M+Across,B,M-Across});
			Tri.Append({N,N+1,N+2,N,N+2,N+3});
		}

		void Star(FVector At,float Size)
		{
			Stroke(At-FVector(0,Size,0),At+FVector(0,Size,0),FVector(0,0,Size*.046));
			Stroke(At-FVector(Size,0,0),At+FVector(Size,0,0),FVector(0,0,Size*.046));
			Stroke(At-FVector(0,0,Size*.42),At+FVector(0,0,Size*.42),FVector(.029*Size,.026*Size,0));
		}

		void Sparks(FVector Center,float T,int32 Count,float Reach)
		{
			if (T<0 || T>=1) { return; }
			FRandomStream Seed(704);
			for (int32 I=0; I<Count; ++I)
			{
				const FVector Dir = Seed.VRand();
				const float Travel = Seed.FRandRange(.32f,1.25f)*Reach;
				const float Age = T*Seed.FRandRange(.9f,1.7f);
				if (Age>=1) { continue; }
				const FVector Tip = Center+Dir*Travel*(1-FMath::Square(1-Age))-FVector(0,0,Age*Age*Reach*.27);
				const FVector Tail = Tip-Dir*(Travel*(1-Age)*.24f);
				Stroke(Tail,Tip,Dir.Cross(FVector(.3,.6,-.7))*(1-Age)*Reach*.005);
			}
		}

		void Arc(FVector Center,FVector U,FVector V,float Radius,float Width,float Start,float End)
		{
			constexpr int32 Samples=60;
			const int32 First=P.Num();
			for (int32 I=0;I<=Samples;++I)
			{
				const float Alpha=float(I)/Samples;
				const float Theta=FMath::Lerp(Start,End,Alpha);
				const FVector Dir=U*FMath::Cos(Theta)+V*FMath::Sin(Theta);
				const float Thickness=Width*FMath::Sin(UE_PI*Alpha);
				P.Add(Center+Dir*Radius);
				P.Add(Center+Dir*(Radius-Thickness));
				if (I)
				{
					const int32 K=First+2*I;
					Tri.Append({K-2,K-1,K,K,K-1,K+1});
				}
			}
		}
	};

	void Descend(FStrokes& Trail,FStrokes& Core,float T)
	{
		if (T<=0 || T>=1) { return; }
		const float Fade = 1-FMath::SmoothStep(.37f,1.f,T);
		// Arc in the blade plane, open to the reverse angle at the release cut.
		const float Sweep = FMath::SmoothStep(.14f,.68f,T);
		const FVector A(.88,.48,0), B(.15,-.28,-.95);
		const float End = -1.43f+2.44f*Sweep;
		const float Start = End-(.34f+1.42f*Fade)*Sweep;
		const FVector Origin(26,-6,83);
		for (int32 I=0;I<3;++I)
		{
			const float R=94+I*16+94*T;
			Trail.Arc(Origin,A,B,R,Fade*(I?2:20),Start,End-.03f*I);
			Core.Arc(Origin,A,B,R+2,Fade*(I?1:3),Start,End-.03f*I);
		}
		Core.Sparks({146,0,98},(T-.28f)*1.42f,89,255);
		if (T>.35f)
		{
			const float Size = 200*Fade*FMath::SmoothStep(.35f,.51f,T);
			const FVector Apex=Origin+A*(94+94*T);
			Core.Stroke(Apex-A*Size,Apex+A*Size,FVector(0,0,.014*Size));
			Core.Star(Apex,Size*.34f);
		}
	}

	void Nova(FStrokes& Layer,FStrokes& Core,float T)
	{
		if (T<=0 || T>=1) { return; }
		const float Fade=1-FMath::SmoothStep(.26f,1.f,T);
		const float Out=FMath::SmoothStep(.02f,.89f,T);
		for (int32 I=0; I<3; ++I)
		{
			const float R=50+Out*(580+I*130);
			for(int32 J=0; J<6; ++J)
			{
				const float A=J*UE_PI/3+T*(I==1?-1:1);
				Layer.Arc(FVector(0,0,6+I*11),FVector::ForwardVector,FVector::RightVector,R,Fade*(I==2?19:8),A,A+1);
			}
		}
		FRandomStream Seed(881);
		for (int32 I=0; I<44; ++I)
		{
			const FVector Direction=FRotator(0,I*360.f/44,0).Vector();
			const FVector At=Direction*(53+Out*Seed.FRandRange(360.f,740.f));
			const float Height=FMath::Sin(T*UE_PI)*Seed.FRandRange(92.f,380.f);
			Layer.Stroke(At,At+Direction*37+FVector(0,0,Height),Direction.Cross(FVector::UpVector)*(Fade*7));
			Core.Stroke(At,At+Direction*37+FVector(0,0,Height),Direction.Cross(FVector::UpVector)*(Fade*1.8));
		}
		Core.Sparks({0,0,80},T,92,540);
	}
}

namespace UE::GlassCourt
{
	void SampleAfterlight(ADreamCourtFighter& Hero,AActor& Actor,int32 Ms,bool InRealm)
	{
		using namespace Afterlight;
		const bool Pair = Hero.Move=="Execute";
		const bool Super = Hero.Move=="Ultimate";
		const bool Visible = !Hero.bSkip && ((Pair && Ms>=430 && Ms<=1245) ||
			(Super && (InRealm ? Ms>=910 : Ms>=2600 && Ms<3240)));
		static const FName Surface(TEXT("CourtAfterlight"));
		static const FName Lamp(TEXT("CourtFlashLight"));
		auto* Mesh=FindObjectFast<UProceduralMeshComponent>(&Actor,Surface);
		auto* Light=FindObjectFast<UPointLightComponent>(&Actor,Lamp);
		if (!Visible)
		{
			if (Mesh && Mesh->IsVisible()) { Mesh->SetVisibility(false); }
			if (Light && Light->IsVisible()) { Light->SetVisibility(false); }
			return;
		}

		if (!Mesh)
		{
			Mesh=NewObject<UProceduralMeshComponent>(&Actor,Surface,RF_Transient);
			Mesh->SetupAttachment(Actor.GetRootComponent());
			Mesh->SetAbsolute(true,true,true);
			Mesh->SetCastShadow(false);
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetCanEverAffectNavigation(false);
			for(int32 I=0;I<2;++I)
			{
				auto* Ink=UMaterialInstanceDynamic::Create(Hero.Court->Glow,Mesh);
				Mesh->SetMaterial(I,Ink);
			}
			Mesh->RegisterComponent();
			Light=NewObject<UPointLightComponent>(&Actor,Lamp,RF_Transient);
			Light->SetupAttachment(Mesh);
			Light->SetCastShadows(false);
			Light->SetAttenuationRadius(280);
			Light->RegisterComponent();
		}
		const FLinearColor Color = Hero.bLance ? FLinearColor(2.8f,1.06f,.13f) : FLinearColor(.03f,1.28f,2.6f);
		Mesh->SetVisibility(true);
		Mesh->SetWorldTransform(InRealm ? FTransform::Identity :
			FTransform(Actor.GetActorQuat(),Actor.GetActorLocation()-FVector(0,0,92)));
		FStrokes Trail, Core;
		float Flash=0;
		FVector Origin(0,0,130);
		if (Pair)
		{
			const float Bind = (Ms-Hero.Marker("Contact"))/275.f;
			const float Strike = (Ms-Hero.Marker("Impact"))/350.f;
			Origin=Strike<0 ? FVector(68,9,146) : FVector(109,0,127);
			Flash=FMath::Max(0.f,1-FMath::Abs(Strike<0 ? Bind : Strike)*4);
			Trail.Sparks({68,9,146},Bind,48,93);
			Core.Sparks({109,0,127},Strike,74,152);
			if (Flash>0) { Core.Star(Origin,36*Flash); }
			if (Strike>0 && Strike<1)
			{
				const FVector A(.95,0,-.312), B(.312,0,.95);
				const FVector Center(32,19,92);
				const float Angle=Strike*1.8f;
				Trail.Arc(Center,A,B,114+30*Strike,8*(1-Strike),Angle-1.25f,Angle);
				Core.Arc(Center,A,B,115+30*Strike,1.5f*(1-Strike),Angle-1.25f,Angle);
			}
		}
		else if (InRealm)
		{
			const float Charge=FMath::SmoothStep(940.f,2290.f,float(Ms));
			Origin=FVector(24,0,205);
			Flash=.19f*Charge;
			if (Ms<2390)
			{
				for (int32 I=0;I<48;++I)
				{
					const float T=FMath::Frac(Ms*.0013f+I*.618034f);
					const float Angle=I*2.4f+T*2.8f;
					const FVector Dir(FMath::Cos(Angle),FMath::Sin(Angle),FMath::Sin(I*1.49f)*.58f);
					const FVector At=Origin+Dir*(58+315*T);
					Trail.Stroke(At,At+Dir*(8+34*Charge),Dir.Cross(FVector::UpVector)*(.65*Charge));
				}
			}
			Descend(Trail,Core,(Ms-2290)/340.f);
		}
		else
		{
			const float T=(Ms-Hero.Marker("Return"))/580.f;
			Flash=.78f*(1-FMath::SmoothStep(.12f,.6f,T));
			Nova(Trail,Core,T);
		}
		const FStrokes* Layers[]={&Trail,&Core};
		for (int32 I=0;I<2;++I)
		{
			const auto& S=*Layers[I];
			if (S.P.IsEmpty()) { Mesh->ClearMeshSection(I); continue; }
			Mesh->CreateMeshSection(I,S.P,S.Tri,{},{},{},{},false);
			if (auto* Mat=Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(I)))
			{
				Mat->SetVectorParameterValue(TEXT("Color"),I==1 ? FLinearColor(3.4f,1.98f,.74f) : Color);
			}
		}
		if (Light)
		{
			Light->SetVisibility(Flash>0);
			Light->SetRelativeLocation(Origin+FVector(0,26,0));
			Light->SetLightColor(Color.GetClamped());
			Light->SetIntensity(Flash*96.f);
		}
	}
}
