// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSandboxDirector.h"
#include "DreamSkillEffects.h"
#include "DreamSkillEffectStatus.h"
#include "DreamSkillMaterialFX.h"
#include "DreamSkillSceneFX.h"
#include "DreamSkillScreenFX.h"
#include "DreamSkillStageShot.h"
#include "Camera/CameraTypes.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/DataAsset.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

#if DSK_WITH_STAGE
#include "DreamStageAsset.h"
#endif

struct FDreamSkillSandboxDirector::FImpl
{
	FDreamSkillStageShot Shot;
	FDreamSkillSceneFX Scene;
	FDreamSkillMaterialFX Material;
	FDreamSkillScreenFX Screen;
	TWeakObjectPtr<UDataAsset> Asset;
	float ReturnAt = MAX_flt, ReturnDuration = 0.f;
};

FDreamSkillSandboxDirector::FDreamSkillSandboxDirector() : Impl(MakeUnique<FImpl>()) {}
FDreamSkillSandboxDirector::~FDreamSkillSandboxDirector() = default;

bool FDreamSkillSandboxDirector::Start(AActor* Host, UDataAsset* Stage, const TMap<FName, TWeakObjectPtr<AActor>>& Roles)
{
	Stop();
	// DreamStage can otherwise acquire the world's first local controller on behalf of a pawn.
	if (!IsValid(Host) || !Host->GetWorld() || Host->GetWorld()->GetFirstPlayerController()) { return false; }
	if (!Impl->Shot.Start(Host, Stage, Roles, false)) { return false; }
	Impl->Asset = Stage;
#if DSK_WITH_STAGE
	for (const auto& Entry : CastChecked<UDreamStageAsset>(Stage)->GetStage().Entries)
	{
		if (Entry.Track == EDnaStageTrack::Camera && Entry.Verb == EDnaStageVerb::BlendBack)
		{
			Impl->ReturnAt = Entry.Start;
			Impl->ReturnDuration = Entry.Over;
			break;
		}
	}
#endif
	return true;
}

bool FDreamSkillSandboxDirector::Camera(int32 Ms, FVector AnchorOffset, FMinimalViewInfo& InOut)
{
	FMinimalViewInfo View = InOut;
	if (!Impl->Shot.Advance(Ms) || !Impl->Shot.Sample(Impl->Asset.Get(), View)) { return false; }
	View.Location += AnchorOffset;
	const float Time = Ms * .001f;
	// The action clock owns the blend back to the sandbox camera. No PlayerCameraManager is present.
	if (Time >= Impl->ReturnAt)
	{
		const float Alpha = Impl->ReturnDuration > 0.f ?
			FMath::SmoothStep(0.f, Impl->ReturnDuration, Time - Impl->ReturnAt) : 1.f;
		View.Location = FMath::Lerp(View.Location, InOut.Location, Alpha);
		View.Rotation = FQuat::Slerp(View.Rotation.Quaternion(), InOut.Rotation.Quaternion(), Alpha).Rotator();
		View.FOV = FMath::Lerp(View.FOV, InOut.FOV, Alpha);
	}
	InOut = View;
	return true;
}

void FDreamSkillSandboxDirector::Capture(AActor* Host, UPoseableMeshComponent* Proxy, UTextureRenderTarget2D* Output,
	const TArray<FDreamSkillEffect>& Selection, int32 Ms, const TMap<FName, TObjectPtr<UObject>>& Assets,
	FMinimalViewInfo& InOut, FDreamSkillEffectStatus& Status)
{
	if (!IsValid(Host) || (Proxy && (!IsValid(Proxy) || Proxy->GetOwner() != Host))) { Stop(); return; }
	TArray<FDreamSkillEffect> LightsAndFX, Filters;
	for (const auto& E : Selection)
	{
		if (E.Kind == EDreamSkillEffectKind::Screen) { Filters.Add(E); }
		else if (E.Kind == EDreamSkillEffectKind::Light && E.Parameter == TEXT("Environment"))
		{
			const float Weight = FMath::Clamp(E.Weight(Ms) * E.Strength, 0.f, 1.f);
			if (Weight <= 0.f) { continue; }
			auto& PP = InOut.PostProcessSettings;
			const auto Base = PP.bOverride_SceneColorTint ? PP.SceneColorTint : FLinearColor::White;
			PP.bOverride_SceneColorTint = true;
			PP.SceneColorTint = Base * FMath::Lerp(FLinearColor::White, E.Color, Weight);
			if (InOut.PostProcessBlendWeight <= 0.f) { InOut.PostProcessBlendWeight = 1.f; }
			++Status.Environment;
		}
		else if (E.Kind == EDreamSkillEffectKind::Niagara || E.Kind == EDreamSkillEffectKind::Light) { LightsAndFX.Add(E); }
	}
	Impl->Material.Apply(Proxy, Selection, Ms, Assets);
	Impl->Scene.Apply(Host, LightsAndFX, Ms, Assets);
	Impl->Screen.Capture(Host->GetWorld(), Output, Filters, Ms);
	Status.MaterialSlots = Impl->Material.Num();
	Status.Lights = Impl->Scene.Lights();
	Status.Particles = Impl->Scene.Particles();
	Status.Screen = Impl->Screen.Num();
}

void FDreamSkillSandboxDirector::Stop()
{
	Impl->Screen.Stop();
	Impl->Scene.Stop();
	Impl->Material.Stop();
	Impl->Shot.Stop();
	Impl->Asset.Reset();
	Impl->ReturnAt = MAX_flt;
}
