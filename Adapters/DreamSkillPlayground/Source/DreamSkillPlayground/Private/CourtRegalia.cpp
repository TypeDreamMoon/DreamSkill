// Copyright DreamMoon. All Rights Reserved.

#include "CourtRegalia.h"
#include "CourtFinish.h"
#include "DreamCourt.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "ReferenceSkeleton.h"

namespace UE::GlassCourt::Regalia
{
	const FName ArmorTag(TEXT("GlassCourt.Armor"));
	const FName SolTag(TEXT("GlassCourt.Sol"));
	const FName RegentTag(TEXT("GlassCourt.Regent"));
	enum ESurface { Ink, Enamel, Edge, Inlay, Light, Count };

	FLinearColor Fire(bool Regent, bool Sol)
	{
		return Regent ? FLinearColor(2.9f,.095f,.026f) :
			Sol ? FLinearColor(2.65f,1.12f,.16f) : FLinearColor(.035f,1.65f,2.6f);
	}

	struct FSection
	{
		TArray<FVector> Points, Normals;
		TArray<int32> Indices;

		void Face(FVector A, FVector B, FVector C, FVector Outside)
		{
			FVector N = (C-A) ^ (B-A);
			if (!N.Normalize()) { return; }
			if ((N | Outside)<0) { Swap(B,C); N = -N; }
			for (FVector P : {A,B,C})
			{
				Indices.Add(Points.Add(P));
				Normals.Add(N);
			}
		}
	};

	// Elliptical cross-sections in centimetres. Drop pulls the centre of the
	// front edge down, allowing a pointed chin and a V-shaped breastplate.
	struct FRing
	{
		double Z, Depth, Width, X = 0, Drop = 0;

		FVector At(double Angle) const
		{
			const double F = FMath::Cos(Angle);
			return FVector(X + Depth*F, Width*FMath::Sin(Angle), Z - Drop*FMath::Max(0., F*2.-1.));
		}
	};

	struct FArmor
	{
		FSection Sections[Count];

		void Band(ESurface Surface, FRing Lower, FRing Upper)
		{
			constexpr int32 Steps = 16;
			for (int32 I=0; I<Steps; ++I)
			{
				const double A = I*2.*UE_DOUBLE_PI/Steps, B = (I+1)*2.*UE_DOUBLE_PI/Steps;
				const FVector Out(FMath::Cos((A+B)*.5), FMath::Sin((A+B)*.5), 0);
				Sections[Surface].Face(Lower.At(A), Upper.At(A), Upper.At(B), Out);
				Sections[Surface].Face(Lower.At(A), Upper.At(B), Lower.At(B), Out);
			}
		}

		// A closed, sharply folded leaf. The offset spine lets a single plate
		// carry two different finishes along a long, readable cutting edge.
		void Leaf(ESurface Base, ESurface Rim, FVector Root, FVector Tip, FVector Span, FVector Rise, double T=.38)
		{
			const FVector Mid = FMath::Lerp(Root, Tip, T);
			const FVector P[] = {Root, Mid+Span, Tip, Mid-Span};
			for (int32 I=0; I<4; ++I)
			{
				const FVector A = P[I], B = P[(I+1)%4];
				const FVector Outside = A+B-Mid*2.;
				Sections[I<2 ? Base : Rim].Face(A,B,Mid+Rise,Outside+Rise);
				Sections[Base].Face(A,B,Mid-Rise,Outside-Rise);
			}
		}
	};

	FArmor Helm(bool Regent, bool Sol)
	{
		FArmor H;
		const FRing Chin{-4,8.6,6.9,4.9,5.9};
		const FRing Jaw{-1,11.5,9.35,3.1,5};
		const FRing Cheek{5,12.3,10,2.6,3.5};
		const FRing Brow{10.4,12.7,10.5,2.45,5.2};
		const FRing Lip{11,12.85,10.55,2.45,5.15};
		const FRing Dome{15,11,9.4,1.6,3};
		const FRing Top{18.6,6.7,6,1,.7};
		H.Band(Ink, {-6.5,3,3,10.2,4.2}, Chin);
		H.Band(Enamel, Chin, Jaw);
		H.Band(Enamel, Jaw, Cheek);
		H.Band(Ink, Cheek, Brow);
		H.Band(Edge, Brow, Lip);
		H.Band(Enamel, Lip, Dome);
		H.Band(Enamel, Dome, Top);
		H.Band(Enamel, Top, {20,0,0,1});

		// The slit follows the wrap of the mask, with a dark gutter above
		// and below. Its outer points continue past the edge of a profile shot.
		for (double S : {-1.,1.})
		{
			const FVector Eye[] = {{15.32,1.1*S,3.25},{14.47,4.05*S,3.75},{11.72,7.55*S,5.7},
				{7.62,9.7*S,7.5},{2.6,10.55*S,8.8}};
			const double Heights[] = {.14,1.32,1.16,.68,.03};
			for (int32 I=0; I<4; ++I)
			{
				const FVector A = Eye[I], B = Eye[I+1];
				const FVector C = B+FVector(0,0,Heights[I+1]), D = A+FVector(0,0,Heights[I]);
				H.Sections[Light].Face(A,B,C,{1,S,0});
				H.Sections[Light].Face(A,C,D,{1,S,0});
			}
			H.Leaf(Enamel, Edge,{14.3,3*S,-5.6},{2,10.8*S,6.2},{1,.85*S,2.2},{1.3,1.8*S,-.2},.56);
			H.Leaf(Edge, Ink,{8.3,8.2*S,-2},{-6,10*S,11},{.6,.2*S,3.4},{1,2*S,.2});
			H.Leaf(Ink, Enamel,{.5,9.5*S,1},{-4,9.1*S,14},{4,0,0},{0,2.4*S,0});
			H.Leaf(Edge, Edge,{-.5,11.4*S,3.8},{-2,11.1*S,11.8},{2.3,0,0},{0,1.4*S,0},.5);
			H.Leaf(Light, Light,{-.7,12.6*S,5.6},{-1.7,12.35*S,10.2},{1,0,0},{0,.35*S,0},.5);
			if (Regent)
			{
				H.Leaf(Enamel,Edge,{7,6*S,9},{-5,17*S,34},{-4,-.7*S,1},{1.3,2.7*S,-.3});
				H.Leaf(Edge,Inlay,{8,5.3*S,11},{8,9.8*S,29},{-.4,2.9*S,.5},{2.4,.7*S,0});
				H.Leaf(Edge,Ink,{-3,8*S,10},{-14,8*S,27},{-3,.5*S,1},{0,2*S,0});
			}
			else if (Sol)
			{
				// Offset swept pinions flank a tall central sun blade.
				for (int32 I=0; I<3; ++I)
				{
					H.Leaf(I==0 ? Edge : Enamel, Edge,{-1,10*S,6.-I},{-20.+I*2,(14.-I)*S,25.-I*6},
						{1.6,0,2.6},{0,1.55*S,0});
				}
			}
			else
			{
				H.Leaf(Enamel,Edge,{7,7*S,8},{-12,16*S,28},{-.4,-2.7*S,2.9},{2.3,2*S,.8});
				H.Leaf(Edge,Inlay,{3,9*S,7},{-18,14*S,18},{.6,0,2},{0,1.35*S,0});
				H.Leaf(Light,Light,{5,10*S,10},{-8,15.1*S,23},{.1,.1*S,.58},{.42,.54*S,0});
			}
			H.Leaf(Edge, Enamel,{-9,1*S,2},{-7,7*S,15},{0,2*S,-1},{-1.5,0,0});
		}
		H.Leaf(Enamel, Ink,{13.1,0,-10.9},{14.4,0,4},{3.6,0,0},{0,3.6,0},.69);
		H.Leaf(Edge, Inlay,{15.2,0,4.6},Sol ? FVector(-6,0,32) : Regent ? FVector(9,0,32) : FVector(4,0,21),
			{0,Sol?2.:3.4,0},{Sol?5.3:3.6,0,1});
		H.Leaf(Light, Light,{15.9,0,6},{Sol ? 12.9 : Regent ? 16.6 : 13.8,0,15.8},{0,1.1,0},{1.25,0,0});
		H.Leaf(Edge, Ink,{-9.6,0,0},{-8,0,17},{0,3,0},{-1.8,0,0});
		H.Leaf(Light,Light,{-10.7,0,4},{-10.5,0,13},{0,.55,0},{-.55,0,0});
		return H;
	}

	FArmor Cuirass(bool Regent)
	{
		FArmor C;
		const FRing Base{-15,15,16.8,2.4,4};
		const FRing Hem{-12,16.8,18.5,1.4,5};
		const FRing Rim{-10.8,17.3,18.8,1.4,5};
		const FRing Bust{-4,18,19,1,3};
		const FRing Yoke{6,14.6,17,.3,4};
		const FRing Collar{10,10.7,12,-1.9,2};
		C.Band(Ink,Base,Hem);
		C.Band(Edge,Hem,Rim);
		C.Band(Enamel,Rim,Bust);
		C.Band(Enamel,Bust,Yoke);
		C.Band(Ink,Yoke,Collar);
		C.Band(Edge,Collar,{11.2,11.2,12.6,-1.9,2});
		C.Band(Enamel,{11.2,11.2,12.6,-1.9,2},{13,7.8,8.25,-2,2});

		for (double S : {-1.,1.})
		{
			C.Leaf(Inlay,Edge,{19,2*S,-8},{6,18*S,9},{-.5,3.4*S,-1.5},{3.9,1.8*S,0},.53);
			C.Leaf(Edge,Ink,{18.6,2*S,-12},{7,18*S,1},{.5,2.2*S,-.8},{3.7,1.6*S,0},.51);
			C.Leaf(Light,Light,{19,3*S,-8.8},{12.5,15.7*S,.8},{0,.46*S,-.46},{2.15,1.85*S,0},.54);
			// Overlapping rear scales frame the spinal jewel during free play.
			C.Leaf(Enamel,Edge,{-16.4,0,-13},{-9,17*S,7},{.4,3*S,-2.6},{-4.2,0,0},.51);
			C.Leaf(Inlay,Enamel,{-17.2,1.2*S,-6},{-10,14*S,9},{0,2.5*S,-2},{-3,0,0},.54);
			C.Leaf(Light,Light,{-17,2*S,-8},{-14,11.5*S,2},{0,.35*S,-.36},{-1.8,0,0});
			if (Regent)
			{
				C.Leaf(Inlay,Edge,{-10,9*S,4},{-18,18*S,21},{0,4*S,-1},{3,.6*S,0});
			}
		}
		for (double F : {-1.,1.})
		{
			const double X = 18.*F+1.;
			C.Leaf(Ink,Edge,{X-F*1.7,0,-19},{X-F*3.8,0,6},{0,6,0},{F*4.9,0,0},.5);
			C.Leaf(Edge,Inlay,{X+F*.3,0,-15.4},{X-F*.6,0,3.4},{0,4.9,0},{F*3.8,0,0},.5);
			C.Leaf(Light,Light,{X+F*2.,0,-11.6},{X+F*1.3,0,.3},{0,2.2,0},{F*2.6,0,0},.5);
		}
		return C;
	}

	FArmor Pauldron(double S, bool Regent, bool Sol)
	{
		FArmor P;
		P.Band(Ink,{-7,9.4,9.5},{-3,11,11.5});
		P.Band(Edge,{-3,11,11.5},{-1.6,11.8,12});
		P.Band(Enamel,{-1.6,11.8,12},{6,10.2,10.6});
		P.Band(Enamel,{6,10.2,10.6},{10,5.2,6});
		P.Band(Inlay,{10,5.2,6},{11.5,0,0});
		const double Width = Regent ? 22. : Sol ? 14. : 17.;
		const double Tip = Regent ? 15. : Sol ? 12. : 8.;
		P.Leaf(Enamel,Edge,{2,2*S,7},{-5,Width*S,Tip},{9,0,0},{0,1*S,4},.45);
		P.Leaf(Inlay,Enamel,{2,8*S,-6},{-6,(Width-1)*S,Tip-3},{8,0,0},{-.4,3.2*S,.7},.41);
		for (double F : {-1.,1.})
		{
			P.Leaf(Edge,Ink,{10*F,1*S,-4},{6*F,11*S,8},{0,1.6*S,-1},{3.1*F,.8*S,.2},.53);
			P.Leaf(Light,Light,{11.4*F,2*S,-2.5},{9.6*F,9*S,5},{0,.55*S,-.27},{1.*F,.6*S,0},.49);
		}
		return P;
	}

	FArmor Belt()
	{
		FArmor B;
		const FRing Lower{-1,14,18.8,.9,2};
		const FRing Middle{.1,14.4,19.3,.9,2};
		const FRing Upper{7,12.5,17.4,0,1};
		B.Band(Edge,Lower,Middle);
		B.Band(Ink,Middle,Upper);
		B.Band(Edge,Upper,{8,12.5,17.4,0,1});
		for (double S : {-1.,1.})
		{
			B.Leaf(Enamel,Edge,{0,16*S,7},{-6,25*S,-22},{10,0,0},{0,4.2*S,0});
			B.Leaf(Inlay,Enamel,{2,17*S,7},{-1,25.5*S,-12},{10,0,0},{0,4.2*S,0});
			B.Leaf(Edge,Ink,{-9,12*S,4},{-17,16*S,-21},{0,5*S,0},{-3.1,0,0});
		}
		B.Leaf(Edge,Inlay,{14.1,0,-5},{12,0,9},{0,6,0},{4.2,0,0},.5);
		B.Leaf(Light,Light,{16.6,0,-1.5},{15.8,0,5.8},{0,2,0},{1.6,0,0},.5);
		return B;
	}

	// Both sleeves run from the elbow/knee towards the distal joint. Keep
	// articulation clear at the ends so a bent wrist cannot clip a rigid plate.
	FArmor Bracer(bool Greave)
	{
		FArmor B;
		const FRing Upper{3.8,6.4,6.1}, Flare{6,7.6,7.2}, Mid{13,6.9,6.6};
		B.Band(Ink,{3,4.1,4.1},Upper);
		B.Band(Edge,Upper,Flare);
		B.Band(Enamel,Flare,Mid);
		B.Band(Ink,Mid,{22,4.9,4.9});
		B.Band(Edge,{22,4.9,4.9},{23,5.,5.});
		B.Band(Enamel,{23,5.,5.},{24,4.6,4.6});
		B.Band(Ink,{24,4.6,4.6},{24.5,3.5,3.5});
		B.Leaf(Enamel,Edge,{6,0,Greave?-1.:3.},{4.7,0,23},{0,5.8,0},{3.1,0,0},.33);
		B.Leaf(Edge,Inlay,{9,0,6},{5.2,0,22},{0,3,0},{2.1,0,0});
		B.Leaf(Light,Light,{9.4,0,7},{6.1,0,20},{0,.58,0},{2.,0,0});
		for (double S : {-1.,1.})
		{
			B.Leaf(Enamel,Inlay,{1,7*S,6},{3,4.6*S,20},{2.4,0,.3},{0,S,0});
		}
		return B;
	}

	// The same reference frame works for a live skeletal mesh and a Realm
	// poseable mesh, including when the proxy first appears mid-strike.
	FTransform Rest(const FReferenceSkeleton& Ref, int32 Index)
	{
		FTransform Result = FTransform::Identity;
		for (; Index!=INDEX_NONE; Index=Ref.GetParentIndex(Index))
		{
			Result *= Ref.GetRefBonePose()[Index];
		}
		return Result;
	}
}

namespace UE::GlassCourt
{
	void Dress(ADreamCourtFighter& Fighter, USkinnedMeshComponent& Body)
	{
		using namespace Regalia;
		const auto& Children = Body.GetAttachChildren();
		for (int32 I=Children.Num()-1; I>=0; --I)
		{
			if (auto* Part = Children[I].Get(); IsValid(Part) && Part->ComponentHasTag(ArmorTag))
			{
				Part->DestroyComponent();
			}
		}

		auto* Court = Fighter.Court.Get();
		if (!Court || !Court->Glow || !Court->Matte || !Body.GetSkinnedAsset() || !Body.GetOwner()) { return; }
		BuildArmor({Court->Glow.Get(), Court->Matte.Get(), Fighter.bEnemy, Fighter.bLance}, Body);
	}

	void BuildArmor(const FCourtFinish& Finish, USkinnedMeshComponent& Body, TArray<USceneComponent*>* PreviewParts)
	{
		using namespace Regalia;
		if (!Finish.Glow || !Finish.Matte || !Body.GetSkinnedAsset()) { return; }
		const bool Regent = Finish.bRegent;
		const bool Sol = Finish.bLance;
		const FLinearColor Palette[Count] = {
			FLinearColor(.009f,.013f,.024f),
			Regent ? FLinearColor(.035f,.018f,.028f) : Sol ? FLinearColor(.71f,.68f,.58f) : FLinearColor(.023f,.073f,.18f),
			Regent || Sol ? FLinearColor(.81f,.39f,.069f) : FLinearColor(.46f,.65f,.81f),
			Regent ? FLinearColor(.36f,.012f,.016f) : Sol ? FLinearColor(.12f,.073f,.033f) : FLinearColor(.041f,.24f,.39f),
			Fire(Regent,Sol)
		};
		UMaterialInstanceDynamic* Materials[Count];
		for (int32 I=0; I<Count; ++I)
		{
			Materials[I] = UMaterialInstanceDynamic::Create(I==Light ? Finish.Glow : Finish.Matte,&Body);
			Materials[I]->SetVectorParameterValue(TEXT("Color"), Palette[I]);
		}
		const FReferenceSkeleton& Ref = Body.GetSkinnedAsset()->GetRefSkeleton();
		const FQuat Facing = FRotator(0,90,0).Quaternion();
		auto Attach = [&](FName Bone, const FArmor& Armor, FVector Scale, FName Pivot = NAME_None, FName Distal = NAME_None)
		{
			const int32 Index = Ref.FindBoneIndex(Bone);
			if (Index==INDEX_NONE) { return; }
			const FTransform Bind = Rest(Ref,Index);
			const int32 PivotBone = Pivot.IsNone() ? Index : Ref.FindBoneIndex(Pivot);
			if (PivotBone==INDEX_NONE) { return; }
			const FVector Centre = Rest(Ref,PivotBone).GetLocation();
			UObject* Outer = PreviewParts ? static_cast<UObject*>(&Body) : Body.GetOwner();
			auto* Part = NewObject<UProceduralMeshComponent>(Outer, NAME_None, RF_Transient);
			Part->ComponentTags.Add(ArmorTag);
			if (Regent) { Part->ComponentTags.Add(RegentTag); }
			if (Sol) { Part->ComponentTags.Add(SolTag); }
			Part->SetCanEverAffectNavigation(false);
			Part->SetGenerateOverlapEvents(false);
			Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Part->SetCastShadow(false);
			Part->SetupAttachment(&Body,Bone);
			FQuat Frame = Facing;
			if (!Distal.IsNone())
			{
				const int32 End = Ref.FindBoneIndex(Distal);
				if (End==INDEX_NONE) { return; }
				const FVector Delta = Rest(Ref,End).GetLocation()-Centre;
				if (Delta.IsNearlyZero()) { return; }
				Scale.Z = Delta.Size()/27.;
				Frame = FRotationMatrix::MakeFromZX(Delta,Facing.GetAxisX()).ToQuat();
			}
			Part->SetRelativeTransform(FTransform(Frame,Centre,Scale).GetRelativeTransform(Bind));
			for (int32 I=0; I<Count; ++I)
			{
				const auto& Section = Armor.Sections[I];
				if (Section.Points.IsEmpty()) { continue; }
				Part->CreateMeshSection(I,Section.Points,Section.Indices,Section.Normals,{},{},{},false);
				Part->SetMaterial(I, Materials[I]);
			}
			if (PreviewParts)
			{
				Part->RegisterComponentWithWorld(Body.GetWorld());
				PreviewParts->Add(Part);
			}
			else { Part->RegisterComponent(); }
		};

		Attach("head",Helm(Regent,Sol),Sol ? FVector(.96,.94,.97) : FVector::OneVector);
		Attach("spine_05",Cuirass(Regent),Sol ? FVector(.91,.87,.94) : FVector::OneVector);
		Attach("pelvis",Belt(),FVector::OneVector);
		// Pivot at the shoulder joint, but turn with the clavicle so the
		// outside edge stays upright even when the weapon arm twists.
		const FVector Size(Sol ? .86 : Regent ? 1.1 : 1.);
		Attach("clavicle_l",Pauldron(-1.,Regent,Sol),Size,"upperarm_l");
		Attach("clavicle_r",Pauldron(1.,Regent,Sol),Size,"upperarm_r");
		const auto Arm = Bracer(false);
		const auto Leg = Bracer(true);
		Attach("lowerarm_l",Arm,Size,NAME_None,"hand_l");
		Attach("lowerarm_r",Arm,Size,NAME_None,"hand_r");
		Attach("calf_l",Leg,Size*1.22,NAME_None,"foot_l");
		Attach("calf_r",Leg,Size*1.22,NAME_None,"foot_r");
	}

	void UpdateDress(USkinnedMeshComponent& Body, float TimeMs, bool bFinisher)
	{
		using namespace Regalia;
		// One material shared by all luminous sections of this body only.
		for (const auto& Child : Body.GetAttachChildren())
		{
			if (!Child || !Child->ComponentHasTag(ArmorTag)) { continue; }
			auto* Part = Cast<UProceduralMeshComponent>(Child.Get());
			if (!Part || Part->GetAttachSocketName()!="head") { continue; }
			if (auto* Glow = Cast<UMaterialInstanceDynamic>(Part->GetMaterial(Light)))
			{
				const FLinearColor Tint = Fire(Part->ComponentHasTag(RegentTag),Part->ComponentHasTag(SolTag));
				const float Gain = bFinisher ? 1.f+.43f*FMath::SmoothStep(0.f,450.f,TimeMs)+.17f*FMath::Sin(.018f*TimeMs) :
					.77f+.1f*FMath::Sin(.0035f*TimeMs);
				Glow->SetVectorParameterValue(TEXT("Color"),Tint*Gain);
			}
			break;
		}
	}
}
