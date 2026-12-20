// Copyright DreamMoon. All Rights Reserved.

#include "DreamCourt.h"
#include "DreamSkillComponent.h"
#include "DreamSkillPresentationComponent.h"
#include "Camera/CameraTypes.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"

void ADreamCourtFighter::BindPrism()
{
	auto* PC = Court->PC.Get();
	if (!PC || !PC->IsLocalController()) { return; }
	Show->SetViewer(PC, EDreamSkillViewPolicy::Full);
	Show->Actors.Add(TEXT("Hero"), this);
	FDreamSkillSpaceBinding Binding;
	Binding.Mesh = GetMesh();
	Binding.Weapon = Weapon;
	// Mesh origin is at the feet. Preserve capsule half-height above the stage floor.
	Binding.SourceToRealm = GetActorTransform().Inverse() * FTransform(FVector(0,0,92));
	const TWeakObjectPtr<ADreamCourtFighter> Weak(this);
	Binding.BuildScene = [Weak](UWorld& World, AActor& Proxy)
	{
		return Weak.IsValid() && Weak->GetWorld()!=&World && Proxy.GetWorld()==&World &&
			!World.GetAuthGameMode() && Weak->Court->BuildFloor(World,true);
	};
	Binding.AcceptFrame = [Weak](UTextureRenderTarget2D& Target, AActor& Proxy)
	{
		if (!Weak.IsValid() || Weak->GetWorld()==Proxy.GetWorld() || !Target.GameThread_GetRenderTargetResource()) { return false; }
		auto* Body = Cast<UPoseableMeshComponent>(Proxy.GetRootComponent());
		auto* Blade = Proxy.FindComponentByClass<UStaticMeshComponent>();
		if (!Body || !Blade || !Body->IsRegistered() || !Blade->IsRegistered() ||
			Body->GetSkinnedAsset()!=Weak->GetMesh()->GetSkinnedAsset() || Blade->GetAttachParent()!=Body ||
			Blade->GetStaticMesh()!=Weak->Weapon->GetStaticMesh() || Blade->GetAttachSocketName()!=TEXT("hand_r")) { return false; }
#if UE_WITH_PSO_PRECACHING
		if (Body->IsPSOPrecaching() || Blade->IsPSOPrecaching()) { return false; }
#endif
		return Target.SizeX>0 && Body->GetNumMaterials()>0 && Blade->GetMaterial(0)!=nullptr;
	};
	if (!Show->BindSpace(PC, TEXT("Prism"), Binding)) { Court->Signal(TEXT("Prism unavailable")); }
}

void ADreamCourtFighter::CalcCamera(float DeltaTime, FMinimalViewInfo& Out)
{
	if (!Court || !Partner) { Super::CalcCamera(DeltaTime, Out); return; }
	const FVector From = GetActorLocation(), To = Partner->GetActorLocation();
	const FVector Target = From + FVector(0,0,25);
	const FVector Axis = (To-From).GetSafeNormal2D();
	const FVector Side = FVector::CrossProduct(FVector::UpVector,Axis);
	const float Kick = Court->Shake;
	const FRotator View(-Court->Pitch, Court->Yaw, 0);
	const float Range = Court->bLock ? FMath::Clamp(float(FVector::Dist2D(From,To))*.12f,0.f,105.f) : 25.f;
	Out.Location = Target - View.Vector()*(385 + Range - Kick*28) + View.RotateVector(FVector(0,74,0));
	FVector Look = Out.Location + View.Vector()*640;
	if (Court->bLock) { Look = Target + Axis*175 + FVector(0,0,-47); }
	if (Move == TEXT("Execute") && Local < Marker("Release"))
	{
		const float Zoom = FMath::SmoothStep(0.f, 650.f, Local);
		Look = (From+To)*.5 + FVector(0,0,26);
		Out.Location = Look + Side*(370-80*Zoom) + Axis*(125*Zoom-60) + FVector(0,0,38-50*Zoom);
	}
	Out.Rotation = (Look-Out.Location).Rotation();
	Out.Rotation.Pitch += Kick*1.4f*FMath::Sin(Clock*140);
	Out.Rotation.Roll = Kick*1.7f*FMath::Cos(Clock*125);
	Out.FOV = 66.f - 4.f*Kick;
	Out.PostProcessBlendWeight = 1.f;
	Out.PostProcessSettings.bOverride_AutoExposureMinBrightness = true;
	Out.PostProcessSettings.bOverride_AutoExposureMaxBrightness = true;
	Out.PostProcessSettings.AutoExposureMinBrightness = 1;
	Out.PostProcessSettings.AutoExposureMaxBrightness = 1;
}
