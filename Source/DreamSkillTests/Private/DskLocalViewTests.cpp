// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillLocalView.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillViewer.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameDelegates.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

namespace UE::DreamSkill::Tests::LocalViews
{
	struct FScreen
	{
		APlayerController* PC = nullptr;
		ACameraActor* Base = nullptr;
		AHUD* HUD = nullptr;

		bool Open(UWorld& World)
		{
			PC = World.SpawnActor<APlayerController>();
			Base = World.SpawnActor<ACameraActor>();
			if (!PC || !Base || !PC->PlayerCameraManager) { return false; }
			PC->SetAsLocalPlayerController();
			PC->SetViewTarget(Base);
			FActorSpawnParameters Params;
			Params.Owner = PC;
			HUD = World.SpawnActor<AHUD>(Params);
			if (!HUD) { return false; }
			PC->MyHUD = HUD;
			HUD->bShowHUD = true;
			return PC->GetViewTarget() == Base && !PC->IsMoveInputIgnored() && !PC->IsLookInputIgnored();
		}

		bool Restored() const
		{
			return PC->GetViewTarget() == Base && HUD->bShowHUD && !PC->IsMoveInputIgnored() && !PC->IsLookInputIgnored();
		}
	};

	struct FFixture
	{
		FTestWorldWrapper World;
		FDreamSkillActionHandle Handle{FGuid::NewGuid(), FGuid::NewGuid(), TEXT("Cast"), 1, 1};
		FDreamSkillViewSpec Spec;
		FMinimalViewInfo Camera;
		FScreen A, B;
		FString Error;

		bool Open(FAutomationTestBase& Test)
		{
			Spec.bEnabled = true;
			Spec.Mode = EDreamSkillViewMode::Override;
			Spec.EnterMs = 350;
			Spec.ReturnMs = 2750;
			Spec.RecoverMs = 3400;
			Spec.FadeMs = 200;
			Spec.Exposure = -2.f;
			Spec.bHideHUD = Spec.bBlockMove = Spec.bBlockLook = true;
			Camera.Location = FVector(123, -456, 78);
			Camera.Rotation = FRotator(-15, 45, 0);
			Camera.FOV = 55.f;
			Camera.PostProcessBlendWeight = .75f;
			Camera.PostProcessSettings.bOverride_BloomIntensity = true;
			Camera.PostProcessSettings.BloomIntensity = 2.25f;
			Camera.PostProcessSettings.bOverride_AutoExposureBias = true;
			Camera.PostProcessSettings.AutoExposureBias = .5f;
			if (!World.CreateTestWorld(EWorldType::Game) || !World.BeginPlayInTestWorld())
			{
				World.ForwardErrorMessages(&Test);
				return false;
			}
			return Test.TestTrue(TEXT("Two local controllers with separate camera targets and HUDs"),
				A.Open(*World.GetTestWorld()) && B.Open(*World.GetTestWorld()));
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalViewIsolation, "DreamSkill.Presentation.LocalView.Isolation",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FLocalViewIsolation::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		const auto H = F.Handle;
		FDreamSkillLocalView A, B;
		if (!A.Begin(F.A.PC, H, F.Spec, F.Error)) { AddError(F.Error); return false; }
		auto* Shot = Cast<ACameraActor>(A.CameraActor());
		if (!TestTrue(TEXT("Real local camera takeover"), Shot && Shot->HasAnyFlags(RF_Transient) && !Shot->GetIsReplicated()
			&& F.A.PC->GetViewTarget() == Shot && A.OriginalTarget() == F.A.Base)) { return false; }
		TestTrue(TEXT("Only active viewer changes"), F.B.Restored() && !F.A.HUD->bShowHUD
			&& F.A.PC->IsMoveInputIgnored() && F.A.PC->IsLookInputIgnored());
		auto Other = F.Spec;
		Other.Mode = EDreamSkillViewMode::World;
		Other.bBlockMove = Other.bBlockLook = Other.bHideHUD = false;
		if (!B.Begin(F.B.PC, H, Other, F.Error)) { AddError(F.Error); return false; }
		auto* OtherShot = Cast<ACameraActor>(B.CameraActor());
		if (!TestTrue(TEXT("Distinct shots, same action"), OtherShot && OtherShot != Shot && B.Sample(H, 1000, F.Camera))) { return false; }
		auto Check = [&](int32 Ms, float ExpectedBias)
		{
			if (!A.Sample(H, Ms, F.Camera)) { return false; }
			FMinimalViewInfo Actual;
			Shot->GetCameraComponent()->GetCameraView(0.f, Actual);
			return Actual.Location.Equals(F.Camera.Location) && Actual.Rotation.Equals(F.Camera.Rotation) && Actual.FOV == 55.f
				&& Actual.PostProcessBlendWeight == .75f && Actual.PostProcessSettings.bOverride_BloomIntensity
				&& Actual.PostProcessSettings.BloomIntensity == 2.25f && Actual.PostProcessSettings.bOverride_AutoExposureBias
				&& FMath::IsNearlyEqual(Actual.PostProcessSettings.AutoExposureBias, ExpectedBias);
		};
		TestTrue(TEXT("Enter, fade, hold and duplicate without drift"), Check(0, .5f) && Check(450, -.5f)
			&& Check(1000, -1.5f) && Check(1000, -1.5f));
		TestTrue(TEXT("Other camera and input retain their world settings"), F.B.PC->GetViewTarget() == OtherShot
			&& OtherShot->GetCameraComponent()->PostProcessSettings.AutoExposureBias == .5f
			&& F.B.HUD->bShowHUD && !F.B.PC->IsMoveInputIgnored() && !F.B.PC->IsLookInputIgnored());
		TestTrue(TEXT("Exit exposure before releasing control"), Check(2650, -.5f) && Check(2750, .5f) && F.A.PC->IsMoveInputIgnored());
		TestTrue(TEXT("Large frame crosses recovery"), A.Sample(H, 5000, F.Camera) && !A.IsActive() && !IsValid(Shot)
			&& F.A.Restored() && B.IsActive());
		B.End(H);
		TestTrue(TEXT("Both controllers restored"), F.A.Restored() && F.B.Restored());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalViewReplacement, "DreamSkill.Presentation.LocalView.Replacement",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FLocalViewReplacement::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		auto H = F.Handle;
		auto Next = H;
		++Next.Generation;
		auto* PC = F.A.PC;
		FDreamSkillLocalView First, Second;
		PC->SetIgnoreMoveInput(true);
		F.A.HUD->bShowHUD = false;
		if (!First.Begin(PC, H, F.Spec, F.Error)) { AddError(F.Error); return false; }
		auto* Old = First.CameraActor();
		if (!Second.Begin(PC, Next, F.Spec, F.Error)) { AddError(F.Error); return false; }
		TestTrue(TEXT("Preemption restores true underlying view"), !IsValid(Old) && !First.IsActive()
			&& Second.IsActive() && Second.OriginalTarget() == F.A.Base);
		First.End(H);
		Second.End(H);
		TestTrue(TEXT("Stale starts and callbacks cannot preempt newer generation"), !First.Begin(PC, H, F.Spec, F.Error)
			&& !Second.Sample(H, 3600, F.Camera) && Second.IsActive() && !F.A.HUD->bShowHUD);
		PC->SetIgnoreLookInput(true);
		PC->SetViewTarget(F.B.Base);
		Second.End(Next);
		TestTrue(TEXT("External cut wins, earlier and later locks survive"), !Second.IsActive() && PC->GetViewTarget() == F.B.Base
			&& !F.A.HUD->bShowHUD && PC->IsMoveInputIgnored() && PC->IsLookInputIgnored());
		PC->SetIgnoreMoveInput(false);
		PC->SetIgnoreLookInput(false);
		PC->SetViewTarget(F.A.Base);
		F.A.HUD->bShowHUD = true;
		TestTrue(TEXT("Exactly one input lock removed"), F.A.Restored() && F.B.Restored());

		auto* Replacement = F.World.GetTestWorld()->SpawnActor<AHUD>();
		if (!TestNotNull(TEXT("Replacement HUD"), Replacement)) { return false; }
		Replacement->bShowHUD = false;
		{
			FDreamSkillLocalView Short;
			if (!Short.Begin(PC, H, F.Spec, F.Error)) { AddError(F.Error); return false; }
			PC->MyHUD = Replacement;
		}
		TestTrue(TEXT("Destructor restores only original HUD"), F.A.Restored() && !Replacement->bShowHUD && PC->GetHUD() == Replacement);
		PC->MyHUD = F.A.HUD;
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalViewRemoval, "DreamSkill.Presentation.LocalView.Removal",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FLocalViewRemoval::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		const auto H = F.Handle;
		FDreamSkillLocalView View;
		auto* Remote = F.World.GetTestWorld()->SpawnActor<APlayerController>();
		if (!TestNotNull(TEXT("Unassigned controller"), Remote)) { return false; }
		TestTrue(TEXT("Unassigned controller rejected"), !Remote->IsLocalPlayerController() && !View.Begin(Remote, H, F.Spec, F.Error));
		auto& Changes = FGameDelegates::Get().GetViewTargetChangedDelegate();
		const auto Subscription = Changes.AddLambda([&](APlayerController* Viewer, AActor*, AActor* Target)
		{
			if (Viewer == F.A.PC && Target != F.A.Base) { View.End(H); }
		});
		const bool bStarted = View.Begin(F.A.PC, H, F.Spec, F.Error);
		Changes.Remove(Subscription);
		TestTrue(TEXT("Skip from inside initial cut restores synchronously"), !bStarted && !View.IsActive() && F.A.Restored());
		if (!View.Begin(F.A.PC, H, F.Spec, F.Error)) { AddError(F.Error); return false; }
		View.CameraActor()->Destroy();
		TestTrue(TEXT("Camera removal unwinds locks"), !View.IsActive() && F.A.Restored() && F.B.Restored());
		auto* Local = NewObject<ULocalPlayer>(GEngine, NAME_None, RF_Transient);
		Local->SwitchController(F.A.PC);
		const bool bActive = View.Begin(F.A.PC, H, F.Spec, F.Error);
		Local->SwitchController(F.B.PC);
		TestTrue(TEXT("Local player controller handoff releases only its old controller"),
			bActive && !View.IsActive() && F.A.Restored() && F.B.Restored());
		F.B.PC->Player = nullptr;
		Local->PlayerController = nullptr;
		if (!View.Begin(F.A.PC, H, F.Spec, F.Error)) { AddError(F.Error); return false; }
		auto* Orphan = View.CameraActor();
		F.A.PC->Destroy();
		TestTrue(TEXT("Controller removal retires local camera"), !View.IsActive() && !IsValid(Orphan) && F.B.Restored());
		return !HasAnyErrors();
	}
}
#endif
