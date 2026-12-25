// Copyright DreamMoon. All Rights Reserved.

#include "DreamCourt.h"
#include "DreamSkillComponent.h"
#include "CourtOrrery.h"
#include "CourtRegalia.h"
#include "CourtArms.h"
#include "CourtAfterlight.h"
#include "DreamSkillPresentationComponent.h"
#include "Camera/CameraTypes.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "PipelineStateCache.h"

namespace UE::GlassCourt
{
	// A scheduled first shot is on the same critical path as a visible mesh.
	// Ask the engine to prioritize unfinished work. Never wait on a shader task here.
	static bool PendingPrismPSO(UPrimitiveComponent& Mesh)
	{
#if UE_WITH_PSO_PRECACHING
		if (Mesh.IsPSOPrecaching())
		{
			if (Mesh.GetPSOPrecacheComponentData().IsPSOPrecacheCalled())
			{
				Mesh.CheckPSOPrecachingAndBoostPriority(EPSOPrecachePriority::Highest);
			}
			return Mesh.IsPSOPrecaching();
		}
#endif
		return false;
	}
}

void ADreamCourtFighter::DropPrismPlan()
{
	if (!PlannedPrismAnchor.IsSet()) { return; }
	PlannedPrismAnchor.Reset();
	if (Show && Court && Court->PC) { Show->CancelPrewarm(Court->PC); }
}

void ADreamCourtFighter::PlanPrism()
{
	// Only a scheduled presentation has advance notice. Free play keeps immediate input.
	if (PlannedPrismAnchor.IsSet() || bEnemy || !Partner || !Show || !Court || !Court->PC || !Move.IsNone() ||
		State.Health <= 0.f || State.Stun > 0.f || State.Broken > 0.f || bCaught) { return; }
	if (Court->bLock) { Face(Partner); }
	BindPrism();
	// Remember a declined request as well. The same action consumes its fallback
	// instead of silently retrying and granting the renderer a fresh deadline.
	PlannedPrismAnchor.Emplace(GetActorTransform());
	PrismPlanExpiry = Clock + .75;
	Show->PrewarmSpace(Court->PC, TEXT("Ultimate"), TEXT("Cast"));
}

void ADreamCourtFighter::BindPrism()
{
	DropPrismPlan();
	auto* PC = Court->PC.Get();
	if (!PC || !PC->IsLocalController()) { return; }
	Show->SetViewer(PC, EDreamSkillViewPolicy::Full);
	Show->Actors.Add(TEXT("Hero"), this);
	if (!Court->StageBudget)
	{
		FDreamSkillSpaceLimits Limits;
#if !UE_BUILD_SHIPPING
		FString Tier;
		if (!FParse::Value(FCommandLine::Get(), TEXT("DreamSkillGPUTier="), Tier))
		{
			Tier = (Court->bProbe || FParse::Param(FCommandLine::Get(), TEXT("DreamSkillRealmPIE"))) ?
				TEXT("Full") : TEXT("Auto");
		}
		Court->bAdaptiveStage = Tier == TEXT("Auto");
		if (Tier == TEXT("Full")) { Limits.TotalBytes = 1600 * 900 * 4; }
		if (Tier == TEXT("Low")) { Limits.TotalBytes = 800 * 450 * 4; }
		if (Tier == TEXT("Field")) { Limits.TotalBytes = 0; }
		if (Tier == TEXT("Late")) { Limits.MaxReadyMs = .01; }
#endif
		Court->StageBudget = MakeShared<FDreamSkillSpaceBudget>(Limits);
	}
	FDreamSkillSpaceBinding Binding;
	Binding.Budget = Court->StageBudget;
	Binding.Mesh = GetMesh();
	Binding.Weapon = Weapon;
	// Mesh origin is at the feet. Preserve capsule half-height above the stage floor.
	Binding.SourceToRealm = GetActorTransform().Inverse() * FTransform(FVector(0,0,92));
	const TWeakObjectPtr<ADreamCourtFighter> Weak(this);
	Binding.BuildScene = [Weak](UWorld& World, AActor& Proxy)
	{
		if (!Weak.IsValid() || Weak->GetWorld()==&World || Proxy.GetWorld()!=&World || World.GetAuthGameMode()) { return false; }
		auto* Body = Cast<UPoseableMeshComponent>(Proxy.GetRootComponent());
		if (!Body || !UE::GlassCourt::BuildOrrery(*Weak->Court,World,Proxy)) { return false; }
		UE::GlassCourt::Dress(*Weak, *Body);
		auto* Grip = Proxy.FindComponentByClass<UStaticMeshComponent>();
		if (!Grip) { return false; }
		UE::GlassCourt::Forge(*Weak,*Grip);
		UE::GlassCourt::PendingPrismPSO(*Body);
		UE::GlassCourt::PendingPrismPSO(*Grip);
		return true;
	};
	Binding.bAnchorToOwner = true;
	Binding.UpdateScene = [Weak](AActor& Proxy,int32 Ms)
	{
		if (auto* Body = Cast<UPoseableMeshComponent>(Proxy.GetRootComponent())) { UE::GlassCourt::UpdateDress(*Body,float(Ms),true); }
		UE::GlassCourt::AnimateOrrery(Proxy,Ms);
		if (Weak.IsValid()) { UE::GlassCourt::SampleAfterlight(*Weak, Proxy,Ms,true); }
	};
	Binding.Grade = [](int32 Ms,FMinimalViewInfo& POV)
	{
		const float Swell = FMath::SmoothStep(1670.f,2350.f,float(Ms));
		const float Accent = FMath::Max(0.f,1.f-FMath::Abs(Ms-2420)/135.f);
		POV.PostProcessBlendWeight = 1;
		auto& PP = POV.PostProcessSettings;
		PP.bOverride_VignetteIntensity = PP.bOverride_BloomIntensity = PP.bOverride_MotionBlurAmount = true;
		PP.VignetteIntensity = .41f;
		PP.BloomIntensity = .32f+.18f*Swell+.55f*Accent;
		PP.MotionBlurAmount = .08f;
		PP.bOverride_AutoExposureBias = true;
		PP.AutoExposureBias = -.48f+.48f*Accent;
		POV.Rotation.Roll += .35f*Swell*FMath::Sin(.052f*Ms) + Accent*1.8f;
		POV.FOV += Accent*3.5f;
	};
	Binding.AcceptFrame = [Weak, LastReason = FName()](UTextureRenderTarget2D& Target, AActor& Proxy) mutable
	{
		const auto Reject = [&](FName Reason)
		{
			if (LastReason != Reason)
			{
				LastReason = Reason;
#if !UE_BUILD_SHIPPING
				if (Weak.IsValid() && Weak->Court && Weak->Court->bProbe)
				{
					UE_LOG(LogTemp, Display, TEXT("DSKCOURT candidate waiting=%s width=%d height=%d"), *Reason.ToString(), Target.SizeX, Target.SizeY);
				}
#endif
			}
			return false;
		};
		if (!Weak.IsValid() || Weak->GetWorld() == Proxy.GetWorld()) { return Reject(TEXT("OwnerWorld")); }
		if (Target.SizeX <= 0 || Target.SizeY <= 0 || !Target.GameThread_GetRenderTargetResource()) { return Reject(TEXT("Surface")); }
		auto* Body = Cast<UPoseableMeshComponent>(Proxy.GetRootComponent());
		auto* Blade = Proxy.FindComponentByClass<UStaticMeshComponent>();
		if (!Body || !Body->IsRegistered() || !Body->GetSkinnedAsset() ||
			Body->GetSkinnedAsset() != Weak->GetMesh()->GetSkinnedAsset()) { return Reject(TEXT("ActorMesh")); }
		if (!Blade || !Blade->IsRegistered() || !Blade->GetStaticMesh() || Blade->GetAttachParent() != Body ||
			Blade->GetStaticMesh() != Weak->Weapon->GetStaticMesh() ||
			Blade->GetAttachSocketName() != TEXT("hand_r")) { return Reject(TEXT("WeaponAttachment")); }
		const bool bBodyPending = UE::GlassCourt::PendingPrismPSO(*Body);
		const bool bWeaponPending = UE::GlassCourt::PendingPrismPSO(*Blade);
		if (bBodyPending || bWeaponPending)
		{
			return Reject(bBodyPending ? (bWeaponPending ? TEXT("BothPSOs") : TEXT("BodyPSO")) : TEXT("WeaponPSO"));
		}
		if (Body->GetNumMaterials() <= 0 || !Body->GetMaterial(0) || !Blade->GetMaterial(0)) { return Reject(TEXT("Material")); }
		return true;
	};
	if (!Show->BindSpace(PC, TEXT("Prism"), Binding)) { Court->Signal(TEXT("Prism unavailable")); }
}

void ADreamCourtFighter::CalcCamera(float DeltaTime, FMinimalViewInfo& Out)
{
	if (!Court || !Partner) { Super::CalcCamera(DeltaTime, Out); return; }
	const FVector From = GetActorLocation(), To = Partner->GetActorLocation();
	const FVector Target = From + FVector(0,0,25);
	const FVector Axis = (To-From).GetSafeNormal2D();
	const float Kick = Court->Shake;
	const FRotator View(-Court->Pitch, Court->Yaw, 0);
	const float Range = Court->bLock ? FMath::Clamp(float(FVector::Dist2D(From,To))*.12f,0.f,105.f) : 25.f;
	Out.Location = Target - View.Vector()*(385 + Range - Kick*28) + View.RotateVector(FVector(0,74,0));
	FVector Look = Out.Location + View.Vector()*640;
	if (Court->bLock) { Look = Target + Axis*175 + FVector(0,0,-47); }
	Out.Rotation = (Look-Out.Location).Rotation();
	Out.Rotation.Pitch += Kick*1.4f*FMath::Sin(Clock*140);
	Out.Rotation.Roll = Kick*1.7f*FMath::Cos(Clock*125);
	Out.FOV = 66.f - 4.f*Kick;
	Out.PostProcessBlendWeight = 1.f;
	Out.PostProcessSettings.bOverride_MotionBlurAmount = true;
	Out.PostProcessSettings.MotionBlurAmount = .075f;
	Out.PostProcessSettings.bOverride_VignetteIntensity = true;
	Out.PostProcessSettings.VignetteIntensity = Move=="Execute" ? .57f : .32f;
	Out.PostProcessSettings.bOverride_AutoExposureMinBrightness = true;
	Out.PostProcessSettings.bOverride_AutoExposureMaxBrightness = true;
	Out.PostProcessSettings.AutoExposureMinBrightness = 1;
	Out.PostProcessSettings.AutoExposureMaxBrightness = 1;
}
