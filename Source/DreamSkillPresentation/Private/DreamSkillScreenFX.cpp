// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillScreenFX.h"
#include "DreamSkillEffects.h"
#include "DreamSkillScreenPass.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RHIGlobals.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "TextureResource.h"
#include "UnrealClient.h"
#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace UE::DreamSkill::Screen
{
	// One pass per view. Overlap from cross-faded cues resolves to the strongest sample of each kind.
	static int32 Sample(const TArray<FDreamSkillEffect>& Effects, int32 Ms, FDreamSkillScreenPass& Out)
	{
		for (const auto& Effect : Effects)
		{
			const float Alpha = FMath::Clamp(Effect.Strength * Effect.Weight(Ms), 0.f, 1.f);
			if (Alpha <= 0.f) { continue; }
			const auto& Color = Effect.Color;
			if (Effect.Parameter.IsNone() || Effect.Parameter == TEXT("Impact"))
			{
				if (Alpha >= Out.ImpactTint.W) { Out.ImpactTint = FVector4f(Color.R, Color.G, Color.B, Alpha); }
				continue;
			}

			const float Radius = Effect.Radius > 1.5f ? .25f : FMath::Max(.001f, Effect.Radius);
			const FVector4f Shape(.5f + float(Effect.Offset.X), .5f + float(Effect.Offset.Y), Radius, Alpha);
			if (Effect.Parameter == TEXT("KeepColor") && Alpha >= Out.Keep.W)
			{
				Out.Keep = Shape;
				Out.KeepTint = FVector4f(Color.R, Color.G, Color.B, 0.f);
			}
			else if (Effect.Parameter == TEXT("Radial") && Alpha >= Out.Radial.W)
			{
				Out.Radial = Shape;
			}
			else if (Effect.Parameter == TEXT("Distort") && Alpha >= Out.Distort.W)
			{
				Out.Distort = Shape;
				Out.Phase = float(FMath::Frac((double(Ms) - Effect.StartMs) * .001 * Effect.Rate)) * UE_TWO_PI;
			}
		}
		return int32(Out.ImpactTint.W > 0.f) + int32(Out.Keep.W > 0.f) + int32(Out.Distort.W > 0.f) + int32(Out.Radial.W > 0.f);
	}

	struct FFrame
	{
		FDreamSkillScreenPass Pass;
		int32 ControllerId = INDEX_NONE;
		bool bRealm = false;

		bool Matches(bool bCapture, int32 PlayerIndex) const
		{
			// UE 5.8 ULocalPlayer::CalcSceneViewInitOptions writes GetControllerId into PlayerIndex.
			return bRealm ? bCapture : (!bCapture && ControllerId != INDEX_NONE && PlayerIndex == ControllerId);
		}
	};

	// Game thread writes one immutable snapshot into each family. Submitted frames can finish
	// independently of the next Apply or Stop. The render thread never resolves a UObject.
	struct FFamily final : ISceneViewFamilyExtentionData
	{
		inline static const TCHAR* const GSubclassIdentifier = TEXT("DreamSkill.ScreenFamily");
		virtual const TCHAR* GetSubclassIdentifier() const override { return GSubclassIdentifier; }

		TMap<const FDreamSkillScreenExtension*, FFrame> Frames;
	};
}

class FDreamSkillScreenExtension final : public FWorldSceneViewExtension
{
public:
	FDreamSkillScreenExtension(const FAutoRegister& Register, UWorld* InWorld)
		: FWorldSceneViewExtension(Register, InWorld) {}

	TWeakObjectPtr<ULocalPlayer> Player;
	TWeakObjectPtr<APlayerController> Controller;
	TWeakObjectPtr<UTextureRenderTarget2D> Output;
	FDreamSkillScreenPass Pass;
	std::atomic<bool> bStopped{false};

	bool ForWorld(const UWorld* Candidate) const { return GetWorld() == Candidate; }

	virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override
	{
		return !bStopped.load() && GetWorld() && FWorldSceneViewExtension::IsActiveThisFrame_Internal(Context);
	}

	virtual void SetupViewFamily(FSceneViewFamily& Family) override
	{
		const auto* Local = Player.Get();
		auto* PC = Controller.Get();
		if (bStopped.load()) { return; }
		if (!Controller.IsExplicitlyNull() && (!PC || !Local || Local->GetPlayerController(PC->GetWorld()) != PC)) { return; }

		const bool bRealm = !Output.IsExplicitlyNull();
		if (bRealm)
		{
			auto* Target = Output.Get();
			if (!Target || Family.RenderTarget != Target->GameThread_GetRenderTargetResource()) { return; }
		}
		else if (!PC || !Local || !Local->ViewportClient || Local->ViewportClient->Viewport != Family.RenderTarget) { return; }

		Family.GetOrCreateExtentionData<UE::DreamSkill::Screen::FFamily>()->Frames.Add(
			this, UE::DreamSkill::Screen::FFrame{Pass, Local ? Local->GetControllerId() : INDEX_NONE, bRealm});
	}

	virtual void SubscribeToPostProcessingPass(EPostProcessingPass Stage, const FSceneView& View,
		FPostProcessingPassDelegateArray& Callbacks, bool bEnabled) override
	{
		if (Stage != EPostProcessingPass::Tonemap || !bEnabled || !View.Family || View.bIsSceneCaptureCube ||
			View.bIsPlanarReflection || View.bIsReflectionCapture || View.GetFeatureLevel() < ERHIFeatureLevel::SM5) { return; }
		const auto* Family = View.Family->GetExtentionData<UE::DreamSkill::Screen::FFamily>();
		const auto* Frame = Family ? Family->Frames.Find(this) : nullptr;
		if (!Frame || !Frame->Matches(View.bIsSceneCapture, View.PlayerIndex)) { return; }

		Callbacks.Add(FPostProcessingPassDelegate::CreateLambda([Sample = Frame->Pass](FRDGBuilder& GraphBuilder,
			const FSceneView& SceneView, const FPostProcessMaterialInputs& Inputs)
		{
			return AddDreamSkillScreenPass(GraphBuilder, SceneView, Inputs, Sample);
		}));
	}
};

FDreamSkillScreenFX::~FDreamSkillScreenFX()
{
	Stop();
}

void FDreamSkillScreenFX::Apply(UWorld* World, APlayerController* Viewer, bool bRealm, const TArray<FDreamSkillEffect>& Effects,
	int32 TimeMs, UTextureRenderTarget2D* RealmOutput)
{
	check(IsInGameThread());
	auto* Local = IsValid(Viewer) ? Viewer->GetLocalPlayer() : nullptr;
	if (!IsValid(Local) || Viewer->IsActorBeingDestroyed() ||
		(bRealm ? (!IsValid(RealmOutput) || Viewer->GetWorld() == World) : Viewer->GetWorld() != World))
	{
		Stop();
		return;
	}

	Update(World, Viewer, bRealm ? RealmOutput : nullptr, Effects, TimeMs);
}

void FDreamSkillScreenFX::Capture(UWorld* World, UTextureRenderTarget2D* Output,
	const TArray<FDreamSkillEffect>& Effects, int32 TimeMs)
{
	check(IsInGameThread());
	if (!IsValid(Output)) { Stop(); return; }
	Update(World, nullptr, Output, Effects, TimeMs);
}

void FDreamSkillScreenFX::Update(UWorld* World, APlayerController* Viewer, UTextureRenderTarget2D* Output,
	const TArray<FDreamSkillEffect>& Effects, int32 TimeMs)
{
	if (Effects.IsEmpty() || !IsValid(World) || World->bIsTearingDown ||
		!GEngine || !GEngine->ViewExtensions || GUsingNullRHI || !FApp::CanEverRender() ||
		World->GetFeatureLevel() < ERHIFeatureLevel::SM5)
	{
		Stop();
		return;
	}

	FDreamSkillScreenPass Current;
	const int32 Active = UE::DreamSkill::Screen::Sample(Effects, TimeMs, Current);
	if (!Active) { Stop(); return; }
	if (!Extension || !Extension->ForWorld(World))
	{
		Stop();
		Extension = FSceneViewExtensions::NewExtension<FDreamSkillScreenExtension>(World);
	}
	Extension->Controller = Viewer;
	Extension->Player = Viewer ? Viewer->GetLocalPlayer() : nullptr;
	Extension->Output = Output;
	Extension->Pass = Current;
	Count = Active;
}

void FDreamSkillScreenFX::Stop()
{
	// A queued view family can still own the extension after this handle releases it.
	if (Extension) { Extension->bStopped.store(true); }
	Extension.Reset();
	Count = 0;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSkillScreenSampleTest, "DreamSkill.Presentation.Screen.SampleAndRouting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamSkillScreenSampleTest::RunTest(const FString&)
{
	using namespace UE::DreamSkill::Screen;
	UE::DreamSkill::Screen::FFrame Frame;
	Frame.ControllerId = 2;
	TestTrue(TEXT("Own viewport"), Frame.Matches(false, 2));
	TestFalse(TEXT("Sibling viewport"), Frame.Matches(false, 1));
	TestFalse(TEXT("Unrelated capture"), Frame.Matches(true, 2));
	Frame.bRealm = true;
	TestTrue(TEXT("Realm capture without a local player"), Frame.Matches(true, INDEX_NONE));
	TestFalse(TEXT("Realm never affects a player camera"), Frame.Matches(false, 2));

	TArray<FDreamSkillEffect> Effects;
	for (FName Kind : {FName(), FName(TEXT("Radial")), FName(TEXT("Distort")), FName(TEXT("KeepColor")), FName(TEXT("Impact"))})
	{
		auto& Effect = Effects.AddDefaulted_GetRef();
		Effect.Kind = EDreamSkillEffectKind::Screen;
		Effect.Parameter = Kind;
		Effect.StartMs = 100;
		Effect.EndMs = 600;
		Effect.FadeInMs = Effect.FadeOutMs = 250;
		Effect.Strength = Kind.IsNone() ? .8f : .4f;
		Effect.Offset = FVector(.125, -.25, 0);
		Effect.Rate = 2.f;
	}
	FDreamSkillScreenPass End;
	TestEqual(TEXT("Four independent channels"), Sample(Effects, 225, Frame.Pass), 4);
	TestEqual(TEXT("Strongest impact after fade"), Frame.Pass.ImpactTint.W, .4f);
	TestEqual(TEXT("Center in local UV"), Frame.Pass.Keep.X, .625f);
	TestEqual(TEXT("Center in local UV, Y down"), Frame.Pass.Keep.Y, .25f);
	TestEqual(TEXT("Default radius"), Frame.Pass.Radial.Z, .25f);
	TestTrue(TEXT("Distortion uses clip time"), FMath::IsNearlyEqual(Frame.Pass.Phase, UE_HALF_PI));
	TestEqual(TEXT("Fade-out"), Sample(Effects, 475, End), 4);
	TestEqual(TEXT("Symmetric fade"), End.Radial.W, Frame.Pass.Radial.W);
	FDreamSkillScreenPass Stopped;
	TestEqual(TEXT("End excluded"), Sample(Effects, 600, Stopped), 0);
	return true;
}
#endif
