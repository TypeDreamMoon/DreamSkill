// Copyright DreamMoon. All Rights Reserved.

#include "DskSandboxCamera.h"
#include "Camera/CameraTypes.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "RHI.h"

namespace UE::DreamSkill::Sandbox
{
	FCamera::~FCamera() { Stop(); }

	bool FCamera::Create(UWorld& Arena, UWorld* Ocean, FString& Error)
	{
		if (!FApp::CanEverRender() || GUsingNullRHI || IsRunningDedicatedServer()) { return true; }
		Image.Reset(NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient));
		Image->ClearColor = FLinearColor::Black;
		Image->InitCustomFormat(1280, 720, PF_B8G8R8A8, false);
		Image->UpdateResourceImmediate(true);
		auto MakeLens = [this](UWorld& World) -> USceneCaptureComponent2D*
		{
			FActorSpawnParameters Spawn;
			Spawn.ObjectFlags = RF_Transient;
			auto* Rig = World.SpawnActor<AActor>(Spawn);
			if (!Rig) { return nullptr; }
			auto* Camera = NewObject<USceneCaptureComponent2D>(Rig, NAME_None, RF_Transient);
			Rig->SetRootComponent(Camera);
			Camera->TextureTarget = Image.Get();
			Camera->bCaptureEveryFrame = false;
			Camera->bCaptureOnMovement = false;
			Camera->bAlwaysPersistRenderingState = true;
			Camera->CaptureSource = SCS_FinalColorLDR;
			Camera->ShowFlags.SetMotionBlur(false);
			Camera->RegisterComponent();
			return Camera;
		};
		ArenaLens = MakeLens(Arena);
		if (Ocean) { OceanLens = MakeLens(*Ocean); }
		if (!ArenaLens.IsValid() || (Ocean && !OceanLens.IsValid()))
		{
			Error = TEXT("Could not allocate the sandbox view"); return false;
		}
		return true;
	}

	void FCamera::Stop()
	{
		for (const auto& Lens : { ArenaLens, OceanLens })
		{
			if (auto* Camera = Lens.Get())
			{
				Camera->TextureTarget = nullptr;
				if (auto* Rig = Camera->GetOwner()) { Rig->Destroy(); }
			}
		}
		ArenaLens.Reset();
		OceanLens.Reset();
		Image.Reset();
	}

	FMinimalViewInfo FCamera::FrameActors(const FFrame& Frame) const
	{
		const auto& Units = Frame.Units;
		const FVector Origin = Units.Num() ? Units[0].Position : FVector(0,0,90);
		const FVector Other = Units.IsValidIndex(Frame.Target) ? Units[Frame.Target].Position : Origin + FVector(120,0,0);
		const FVector Center = Origin + (Other - Origin).GetClampedToMaxSize(1250.) * .5 + FVector(0,0,6);
		const double Scale = FMath::Clamp(FVector::Dist(Origin, Other) / 510., 1., 2.7);
		FMinimalViewInfo Result;
		Result.Location = Center + FVector(-145, 635, 308) * Scale;
		Result.Rotation = (Center - Result.Location).Rotation();
		Result.FOV = 63.f;
		Result.PostProcessBlendWeight = 1.f;
		auto& PP = Result.PostProcessSettings;
		PP.bOverride_AutoExposureMethod = true;
		PP.AutoExposureMethod = AEM_Manual;
		PP.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
		PP.AutoExposureApplyPhysicalCameraExposure = false;
		PP.bOverride_AutoExposureBias = true;
		PP.AutoExposureBias = -.45f;
		return Result;
	}

	void FCamera::Capture(const FMinimalViewInfo& POV, bool bOcean)
	{
		auto* Lens = bOcean ? OceanLens.Get() : ArenaLens.Get();
		if (!Lens || !Lens->IsRegistered() || !Image) { return; }
		Lens->SetCameraView(POV);
		Lens->PostProcessSettings = POV.PostProcessSettings;
		Lens->PostProcessBlendWeight = POV.PostProcessBlendWeight;
		Lens->CaptureScene();
	}

	UTextureRenderTarget2D* FCamera::Output() const { return Image.Get(); }
}
