// Copyright DreamMoon. All Rights Reserved.

#include "CourtOrrery.h"
#include "DreamCourt.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace UE::GlassCourt::Orrery
{
	const FVector Eclipse(-960, 0, 200);
	const FLinearColor Amber(1.15f, .44f, .078f);
	const FLinearColor Ice(.09f, .49f, .96f);
	const FLinearColor Pearl(1.75f, 1.32f, .69f);

	FVector Radial(float Degrees)
	{
		float S, C;
		FMath::SinCos(&S, &C, FMath::DegreesToRadians(Degrees));
		return FVector(C, S, 0);
	}

	// All dials are built flat, with a local Z spindle. The same geometry
	// can then be used for the floor, the upright clock and inclined orbits.
	struct FInk
	{
		TArray<FVector> Points;
		TArray<int32> Indices;
		TArray<FVector2D> UV;

		void Triangle(FVector A, FVector B, FVector C)
		{
			const int32 N = Points.Num();
			Points.Append({ A, B, C });
			Indices.Append({ N, N+1, N+2 });
		}

		void Quad(FVector A, FVector B, FVector C, FVector D)
		{
			const int32 N = Points.Num();
			Points.Append({ A, B, C, D });
			Indices.Append({ N, N+1, N+2, N, N+2, N+3 });
		}

		void Gem(FVector Center, FVector Major, FVector Minor)
		{
			Quad(Center-Major, Center+Minor, Center+Major, Center-Minor);
		}

		void Disc(float Radius)
		{
			for (int32 I=0; I<180; ++I)
			{
				Triangle(FVector::ZeroVector, Radial(2*I+2)*Radius, Radial(2*I)*Radius);
			}
		}

		void Arc(float Radius, float Width, float Start=0, float Sweep=360, bool Taper=false)
		{
			const int32 N = FMath::CeilToInt(Sweep*.5f);
			FVector A=FVector::ZeroVector, B=FVector::ZeroVector;
			for (int32 I=0; I<=N; ++I)
			{
				const float U = float(I)/N;
				const FVector Axis = Radial(Start+Sweep*U);
				const float Half = .5f*Width*(Taper ? .04f+.96f*U*U : 1.f);
				const FVector C = Axis*(Radius+Half), D = Axis*(Radius-Half);
				if (I) { Quad(A, B, C, D); }
				A = D;
				B = C;
			}
		}
	};

	struct FWorkshop
	{
		ADreamCourtMode& Court;
		AActor& Proxy;
		USceneComponent& Origin;
		FName TextureParameter;

		UProceduralMeshComponent* Layer(FName Name, FVector Center=FVector::ZeroVector)
		{
			auto* Mesh = NewObject<UProceduralMeshComponent>(&Proxy, Name, RF_Transient);
			Mesh->SetupAttachment(&Origin);
			Mesh->SetRelativeLocation(Center);
			Mesh->SetCanEverAffectNavigation(false);
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetCastShadow(false);
			return Mesh;
		}

		void Paint(UProceduralMeshComponent* Mesh, const FInk& Ink, FLinearColor Color,
			UTexture2D* Pattern=nullptr, bool Matte=false)
		{
			auto* MID = UMaterialInstanceDynamic::Create(Matte ? Court.Matte.Get() : Court.Glow.Get(), Mesh);
			MID->SetVectorParameterValue(TEXT("Color"), Color);
			if (Pattern) { MID->SetTextureParameterValue(TextureParameter, Pattern); }
			const int32 Slot = Mesh->GetNumSections();
			Mesh->SetMaterial(Slot, MID);
			Mesh->CreateMeshSection(Slot, Ink.Points, Ink.Indices, {}, Ink.UV, {}, {}, false);
		}

		void Light(FRotator Rotation, FLinearColor Color, float Strength)
		{
			auto* Sun = NewObject<UDirectionalLightComponent>(&Proxy);
			Sun->SetupAttachment(&Origin);
			Sun->SetRelativeRotation(Rotation);
			Sun->SetIntensity(Strength);
			Sun->SetLightColor(Color);
			Sun->SetCastShadows(false);
			Sun->RegisterComponent();
		}
	};

	// The engine's additive EmissiveMeshMaterial accepts a texture as well
	// as a tint. Generate both maps in memory, without editor-only materials.
	template<class FSample>
	UTexture2D* Map(int32 Width, int32 Height, FSample Sample)
	{
		TArray<FColor> Pixels;
		Pixels.Reserve(Width*Height);
		for (int32 Y=0; Y<Height; ++Y)
		{
			for (int32 X=0; X<Width; ++X)
			{
				const FLinearColor C = Sample((X+.5f)/Width, (Y+.5f)/Height);
				Pixels.Add(C.ToFColorSRGB().WithAlpha(255));
			}
		}
		return UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8, NAME_None,
			TConstArrayView64<uint8>(reinterpret_cast<const uint8*>(Pixels.GetData()), Pixels.Num()*sizeof(FColor)));
	}

	FLinearColor Nebula(float U, float V)
	{
		const FVector Axis = Radial(360*U);
		const float H = V-.5f;
		FVector P = Axis*2.6 + FVector(0, 0, H*10.);
		float Dust = 0, Weight = .63f;
		for (int32 Octave=0; Octave<5; ++Octave)
		{
			Dust += Weight*FMath::PerlinNoise3D(P);
			P = P*2.07+FVector(7, 13, 1);
			Weight *= .53f;
		}
		const float D = H-.045f-.083f*FMath::Sin(U*4*PI+.4f)+.105f*Dust;
		const float Band = FMath::Exp(-FMath::Abs(D)*23.f);
		const float Haze = FMath::Exp(-FMath::Abs(H)*10.f);
		const float Wisps = FMath::Max(.04f, .58f+Dust);
		return FLinearColor(.003f,.006f,.026f) + FLinearColor(.008f,.043f,.11f)*Haze
			+ FLinearColor(.11f,.063f,.39f)*(Wisps*Band)
			+ FLinearColor(.014f,.29f,.42f)*(Band*Band*Wisps*Wisps);
	}

	void Firmament(FWorkshop& W, UTexture2D* Sky)
	{
		auto* Dome = W.Layer(TEXT("OrrerySky"));
		FInk Canvas, Stars, Beacons;
		auto Sphere = [](float U, float V)
		{
			const float Elevation = (V-.5f)*PI;
			return (Radial(U*360)*FMath::Cos(Elevation)+FVector(0,0,FMath::Sin(Elevation)))*8400.;
		};
		for (int32 Y=0; Y<24; ++Y)
		{
			for (int32 X=0; X<64; ++X)
			{
				const float A=X/64.f, B=(X+1)/64.f, C=Y/24.f, D=(Y+1)/24.f;
				Canvas.Quad(Sphere(A,C), Sphere(B,C), Sphere(B,D), Sphere(A,D));
				Canvas.UV.Append({ FVector2D(A,C), FVector2D(B,C), FVector2D(B,D), FVector2D(A,D) });
			}
		}
		FRandomStream Seed(811);
		for (int32 I=0; I<2700; ++I)
		{
			const float Angle = Seed.FRandRange(0,360);
			const FVector Side = Radial(Angle+90);
			const FVector P = Sphere(Angle/360, Seed.FRandRange(.29f,.79f))*.94;
			const FVector Up = FVector::CrossProduct(P, Side).GetSafeNormal();
			const float Size = Seed.FRandRange(3,10);
			Stars.Gem(P, Side*Size, Up*Size);
			if (I%19==0)
			{
				Beacons.Gem(P, Up*(Size*4.8f), Side*(Size*.51f));
				Beacons.Gem(P, Up*(Size*.47f), Side*(Size*3.f));
			}
		}
		W.Paint(Dome, Canvas, FLinearColor(.55f,.55f,.55f), Sky);
		W.Paint(Dome, Stars, FLinearColor(.34f,.54f,.96f));
		W.Paint(Dome, Beacons, Pearl);
		Dome->RegisterComponent();
	}

	FLinearColor Corona(float U, float V)
	{
		const float A = U*2*PI;
		const float Flare = .6f+.18f*FMath::Sin(A*7)+.14f*FMath::Sin(A*21)+.07f*FMath::Sin(A*133);
		const float Plume = FMath::Exp(-V*6.f/FMath::Max(.2f,Flare));
		return FLinearColor(.74f,.25f,.032f)*FMath::Exp(-V*51)
			+ FLinearColor(.25f,.085f,.026f)*(Plume*Flare)
			+ FLinearColor(.042f,.018f,.075f)*FMath::Square(1.f-V);
	}

	void Occultation(FWorkshop& W, UTexture2D* Fire)
	{
		auto* Moon = W.Layer(TEXT("OrreryMoon"), Eclipse);
		FInk Umbra, Rim, Rays;
		Umbra.Disc(224);
		Rim.Arc(226, 4.5f);
		Rim.Arc(234, 1.4f, 115, 118, true);
		Rim.Arc(231, 2.1f, 265, 88, true);
		Rim.Gem(Radial(33)*227, Radial(33)*37, Radial(123)*4);
		Rim.Gem(Radial(33)*227, Radial(33)*5, Radial(123)*61);
		for (int32 I=0; I<180; ++I)
		{
			const FVector A = Radial(I*2), B = Radial(I*2+2);
			Rays.Quad(A*224, B*224, B*474, A*474);
			const float L=I/180.f, R=(I+1)/180.f;
			Rays.UV.Append({ FVector2D(L,.006), FVector2D(R,.006), FVector2D(R,.994), FVector2D(L,.994) });
		}
		W.Paint(Moon, Umbra, FLinearColor(.005f,.009f,.029f), nullptr, true);
		W.Paint(Moon, Rays, FLinearColor(1.3f,1.3f,1.3f), Fire);
		W.Paint(Moon, Rim, Pearl);
		Moon->RegisterComponent();
	}

	void Astrolabe(FWorkshop& W, FName Name, float Radius, int32 Hours, FLinearColor Color)
	{
		auto* Dial = W.Layer(Name, Eclipse+FVector(12,0,0));
		FInk Rule, Scale, Hands;
		Rule.Arc(Radius, 1.75f);
		Rule.Arc(Radius+31, .95f);
		Rule.Arc(Radius+48, 1.1f);
		for (int32 I=0; I<Hours; ++I)
		{
			const float Span = 360.f/Hours, Angle = Span*I;
			const FVector Out=Radial(Angle), Side=Radial(Angle+90);
			Scale.Arc(Radius+38, 2.6f, Angle+Span*.1f, Span*.8f, true);
			Hands.Gem(Out*(Radius+16), Out*(I%3?21:44), Side*(I%3?4:7));
			Hands.Gem(Out*(Radius+53), Side*12, Out*2);
			for (int32 J=1; J<10; ++J)
			{
				const FVector R = Radial(Angle+Span*J/10);
				const FVector T = Radial(Angle+Span*J/10+90)*.95f;
				const FVector P = R*(Radius+5), Q=R*(Radius+(J==5?23:14));
				Scale.Quad(P-T, Q-T, Q+T, P+T);
			}
			if (I%3==0)
			{
				// Forked points along each cardinal axis.
				for (float Sign : {-1.f,1.f})
				{
					Rule.Triangle(Out*(Radius+112), Out*(Radius+44)+Side*(27*Sign), Out*(Radius+50)+Side*(15*Sign));
				}
			}
		}
		W.Paint(Dial, Rule, Color*.48f);
		W.Paint(Dial, Scale, Color);
		W.Paint(Dial, Hands, Pearl);
		Dial->RegisterComponent();
	}

	void Compass(FWorkshop& W)
	{
		auto* Floor = W.Layer(TEXT("OrreryStone"), FVector(0,0,-2));
		FInk Basalt;
		Basalt.Disc(352);
		W.Paint(Floor, Basalt, FLinearColor(.012f,.028f,.069f), nullptr, true);
		Floor->RegisterComponent();
		auto* Face = W.Layer(TEXT("OrreryFloor"), FVector(0,0,-.6));
		FInk Lines, Points, Border;
		for (const float R : { 69.f, 84.f, 238.f, 242.f, 304.f, 348.f }) { Lines.Arc(R, 1.2f); }
		for (int32 I=0; I<16; ++I)
		{
			const FVector Out=Radial(I*22.5f), Side=Radial(I*22.5f+90);
			const float Tip = I%2 ? 179.f : 230.f;
			for (float Sign : {-1.f,1.f})
			{
				const FVector Edge=Out*116+Side*(Sign*14);
				Lines.Triangle(Out*86, Edge, Edge+Out*4);
				Lines.Triangle(Out*Tip, Edge, Edge+Out*9);
			}
			Points.Gem(Out*276, Out*26, Side*5);
			Points.Arc(322, 2.2f, I*22.5f+1, 20.5f, true);
			Border.Arc(346, 4, I*22.5f+2, 18.5f);
			Border.Gem(Out*76, Out*6, Side*2);
		}
		W.Paint(Face, Lines, Ice*.34f);
		W.Paint(Face, Points, Amber);
		W.Paint(Face, Border, Ice);
		Face->RegisterComponent();
	}

	void Belt(FWorkshop& W, FName Name, float Radius, FLinearColor Color)
	{
		auto* Band = W.Layer(Name);
		FInk Silk, Comets, Dust;
		FRandomStream Seed(int32(Radius)+73);
		for (int32 I=0; I<5; ++I)
		{
			const float R=Radius+I*17;
			Silk.Arc(R, I==0?2.f:1.f);
			for (int32 J=0; J<3; ++J)
			{
				const float A = J*120+I*137;
				const FVector P=Radial(A)*R;
				Comets.Arc(R, 3.1f, A-65, 65, true);
				Comets.Gem(P, Radial(A)*5, Radial(A+90)*13);
				Comets.Gem(P, FVector(0,0,18), Radial(A+90)*2);
			}
		}
		for (int32 I=0; I<470; ++I)
		{
			const float A = Seed.FRandRange(0,360);
			const float Size = Seed.FRandRange(.8f,3.8f);
			const float R = Radius+Seed.FRandRange(-63,125);
			const FVector P = Radial(A)*R+FVector(0,0,Seed.FRandRange(-58,58));
			Dust.Gem(P, FVector(0,0,Size), Radial(A+90)*(Size*1.7f));
		}
		W.Paint(Band, Silk, Color*.28f);
		W.Paint(Band, Comets, Color);
		W.Paint(Band, Dust, Color*.72f);
		Band->RegisterComponent();
	}

	void Pendants(FWorkshop& W)
	{
		auto* Choir = W.Layer(TEXT("OrreryPendants"));
		FInk Lapis, Glass, Gilt;
		for (int32 I=0; I<24; ++I)
		{
			const float Angle=I*15+7.5f;
			if (FMath::Abs(Angle-180)<31) { continue; }
			const FVector Axis = Radial(Angle), Side = Radial(Angle+90);
			const float Length = I%3 ? 84.f : 194.f;
			const FVector P=Axis*(I%3?1090:1240)+FVector(0,0,212+107*FMath::Sin(Angle*PI/30));
			const FVector A=P-FVector(0,0,Length), B=P+FVector(0,0,Length*.58f);
			const FVector C=P-Side*(Length*.16f), D=P+Side*(Length*.16f);
			const FVector Edge=P-Axis*(Length*.14f)+FVector(0,0,Length*.12f);
			Lapis.Triangle(A,C,Edge);
			Lapis.Triangle(B,D,Edge);
			Glass.Triangle(A,D,Edge);
			Glass.Triangle(B,C,Edge);
			Gilt.Triangle(A,Edge,Edge+Side*2.8);
			Gilt.Gem(B+FVector(0,0,29), FVector(0,0,22), Side*5);
			Gilt.Gem(A-FVector(0,0,56), FVector(0,0,48), Side*1.5);
		}
		W.Paint(Choir, Lapis, FLinearColor(.041f,.075f,.24f));
		W.Paint(Choir, Glass, FLinearColor(.03f,.32f,.65f));
		W.Paint(Choir, Gilt, Amber);
		Choir->RegisterComponent();
	}
}

namespace UE::GlassCourt
{
	bool BuildOrrery(ADreamCourtMode& Court, UWorld& World, AActor& Proxy)
	{
		using namespace Orrery;
		if (Proxy.GetWorld()!=&World || Court.GetWorld()==&World || !Proxy.GetRootComponent() ||
			!Court.Glow || !Court.Matte) { return false; }

		TArray<FMaterialParameterInfo> TextureSlots;
		TArray<FGuid> Ids;
		Court.Glow->GetAllTextureParameterInfo(TextureSlots, Ids);
		if (TextureSlots.Num()!=1) { return false; }
		UTexture2D* Sky = Map(512, 256, Nebula);
		UTexture2D* Fire = Map(512, 96, Corona);
		if (!Sky || !Fire) { return false; }

		// The stage shares the replica's lifetime, never the source actor's.
		// Absolute axes keep its horizon still when the pose or root changes.
		auto* Origin = NewObject<USceneComponent>(&Proxy, TEXT("OrreryOrigin"), RF_Transient);
		Origin->SetupAttachment(Proxy.GetRootComponent());
		Origin->SetAbsolute(true,true,true);
		Origin->SetRelativeTransform(FTransform::Identity);
		Origin->RegisterComponent();

		FWorkshop W { Court, Proxy, *Origin, TextureSlots[0].Name };
		W.Light(FRotator(-39,-144,0), FLinearColor(.84f,.92f,1), 3.25f);
		W.Light(FRotator(-18,31,0), FLinearColor(.27f,.51f,1), 3.65f);
		W.Light(FRotator(-12,-18,0), FLinearColor(1,.49f,.19f), 1.55f);
		Firmament(W, Sky);
		Occultation(W, Fire);
		Astrolabe(W, TEXT("OrreryHours"), 288, 12, Amber);
		Astrolabe(W, TEXT("OrreryMinutes"), 436, 18, Ice);
		Compass(W);
		Belt(W, TEXT("OrreryEast"), 843, Ice);
		Belt(W, TEXT("OrreryWest"), 1410, Amber);
		Pendants(W);
		AnimateOrrery(Proxy, 560);
		return true;
	}

	void AnimateOrrery(AActor& Proxy, int32 Ms)
	{
		using namespace Orrery;
		const float T = FMath::Clamp((Ms-560)*.001f,0.f,2.05f);
		const float Focus = FMath::SmoothStep(.89f,1.83f,T);
		const float Break = FMath::SmoothStep(1.83f,2.05f,T);
		const float Spin = 17*T + 39*Focus + 13*Break;
		const FQuat Upright = FRotationMatrix::MakeFromXY(FVector::RightVector, FVector::UpVector).ToQuat();
		auto Move = [&Proxy](FName Name, FVector Center, FQuat Axis, float Degrees, float Size=1.f)
		{
			if (auto* Mesh = FindObjectFast<UProceduralMeshComponent>(&Proxy, Name))
			{
				const FQuat Turn(FVector::UpVector, FMath::DegreesToRadians(Degrees));
				Mesh->SetRelativeTransform(FTransform(Axis*Turn, Center, FVector(Size)));
			}
		};
		Move(TEXT("OrreryMoon"), Eclipse, Upright, Spin*.46f, 1+.033f*Focus+.25f*Break);
		Move(TEXT("OrreryHours"), Eclipse+FVector(12,0,0), Upright, -Spin, 1.07f-.10f*Focus+.57f*Break);
		Move(TEXT("OrreryMinutes"), Eclipse+FVector(36,0,0), Upright, Spin*.63f, 1.06f-.16f*Focus+.82f*Break);
		Move(TEXT("OrreryFloor"), FVector(0,0,-.6), FQuat::Identity, -Spin*.43f, 1+.44f*Break);
		Move(TEXT("OrreryEast"), FVector(0,0,95+94*Focus), FRotator(9,0,19-13*Focus).Quaternion(), Spin*1.4f, 1-.13f*Focus+.42f*Break);
		Move(TEXT("OrreryWest"), FVector(0,0,221-66*Focus), FRotator(-10,0,-19+10*Focus).Quaternion(), -Spin*.85f);
		Move(TEXT("OrreryPendants"), FVector(0,0,46*Focus+106*Break), FQuat::Identity, 3*T-5, 1+.14f*Break);
	}
}
