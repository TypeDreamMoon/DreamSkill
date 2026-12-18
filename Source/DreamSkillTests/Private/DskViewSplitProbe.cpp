// Copyright DreamMoon. All Rights Reserved.

#include "DskViewSplitProbe.h"
#include "DreamSkillExecution.h"
#include "DreamSkillLocalView.h"
#include "DreamSkillView.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace UE::DreamSkill::Tests::SplitView
{
	static bool Enabled()
	{
		return FParse::Param(FCommandLine::Get(), TEXT("DreamSkillSplitView"))
			&& FString(FApp::GetProjectName()) == TEXT("DreamStageTestHost") && !GIsEditor && !IsRunningCommandlet()
			&& !IsRunningDedicatedServer() && IsRunningGame();
	}

	static const TCHAR* Phases[] = {TEXT("01-baseline"), TEXT("02-local-exposure"), TEXT("03-local-camera"), TEXT("04-skip-restored")};
	static const FVector Center(0, 0, 1600);

	// A single, stationary calibration scene shared by both views. No global lighting or renderer changes.
	static bool BuildScene(AActor& Stage)
	{
		auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		auto* Cylinder = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
		auto* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
		auto* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
		if (!Cube || !Cylinder || !Sphere || !Base) { return false; }
		auto* Root = NewObject<USceneComponent>(&Stage);
		Stage.SetRootComponent(Root);
		Root->RegisterComponent();
		Root->SetWorldLocation(Center);
		auto Paint = [&](FLinearColor Color)
		{
			auto* Material = UMaterialInstanceDynamic::Create(Base, &Stage);
			Material->SetVectorParameterValue(TEXT("Color"), Color);
			return Material;
		};
		auto* Stone = Paint({.11f, .17f, .26f});
		auto* Glass = Paint({.04f, .47f, .72f});
		auto* Gold = Paint({.94f, .48f, .09f});
		auto* Pearl = Paint({.70f, .81f, .90f});
		auto Shape = [&](UStaticMesh* Mesh, UMaterialInterface* Material, FVector At, FVector Scale, FRotator Turn = FRotator::ZeroRotator)
		{
			auto* Piece = NewObject<UStaticMeshComponent>(&Stage);
			Piece->SetMobility(EComponentMobility::Movable);
			Piece->SetupAttachment(Root);
			Piece->SetStaticMesh(Mesh);
			Piece->SetMaterial(0, Material);
			Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Piece->SetRelativeTransform(FTransform(Turn, At, Scale));
			Piece->RegisterComponent();
		};
		Shape(Cube, Stone, {0, 0, -9}, {21, 65, .18});
		Shape(Cube, Stone, {470, 0, 475}, {.2, 75, 10});
		for (int32 I = -5; I <= 5; ++I)
		{
			Shape(Cube, Glass, {450, I * 115., 180}, {.25, .12, 3.6});
			Shape(Cube, Pearl, {-50, I * 96., .2}, {14, .012, .004});
		}
		for (int32 I = 0; I < 3; ++I)
		{
			Shape(Cylinder, I == 1 ? Gold : Pearl, {0, 0, 6. + 12. * I}, FVector(2.7 - .55 * I, 2.7 - .55 * I, .12));
		}
		for (int32 Side : {-1, 1})
		{
			for (int32 I = 0; I < 3; ++I)
			{
				const FVector P(-100. + I * 170., Side * (265. - I * 22.), 0.);
				Shape(Cylinder, Pearl, P + FVector(0, 0, 75), {.38, .38, 1.5});
				Shape(Cylinder, Gold, P + FVector(0, 0, 146), {.52, .52, .12});
				Shape(Cube, Glass, P + FVector(0, 0, 185), {.37, .37, .37}, FRotator(45, 0, 45));
			}
		}
		Shape(Sphere, Glass, {0, 0, 123}, FVector(.84));
		for (int32 I = 0; I < 24; ++I)
		{
			const double Radians = I * UE_TWO_PI / 24.;
			Shape(Cube, I % 6 == 0 ? Pearl : Gold, {0., 72 * FMath::Cos(Radians), 123 + 72 * FMath::Sin(Radians)},
				{.075, I % 6 == 0 ? .17 : .06, .155}, FRotator(0, 0, -I * 15.));
		}
		auto* Sun = NewObject<UDirectionalLightComponent>(&Stage);
		Sun->SetMobility(EComponentMobility::Movable);
		Sun->SetupAttachment(Root);
		Sun->SetRelativeRotation(FRotator(-40, 32, 0));
		Sun->SetIntensity(4.f);
		Sun->RegisterComponent();
		for (int32 Side : {-1, 1})
		{
			auto* Rim = NewObject<UPointLightComponent>(&Stage);
			Rim->SetMobility(EComponentMobility::Movable);
			Rim->SetupAttachment(Root);
			Rim->SetRelativeLocation(FVector(75, Side * 160., 125));
			Rim->SetCastShadows(false);
			Rim->SetLightColor(Side < 0 ? FLinearColor(.06f, .55f, 1.f) : FLinearColor(1.f, .38f, .1f));
			Rim->SetIntensity(2300);
			Rim->SetAttenuationRadius(450);
			Rim->RegisterComponent();
		}
		return true;
	}

	static FMinimalViewInfo Camera(bool bClose)
	{
		FMinimalViewInfo View;
		View.Location = Center + (bClose ? FVector(-520, -320, 192) : FVector(-790, 0, 258));
		View.Rotation = (Center + FVector(0, 0, bClose ? 122 : 105) - View.Location).Rotation();
		View.FOV = bClose ? 46.f : 58.f;
		// ACameraActor defaults to 16:9 while FMinimalViewInfo defaults to 4:3.
		// Even without letterboxing a Y-axis projection uses this value to derive vertical FOV.
		View.AspectRatio = 16.f / 9.f;
		View.bConstrainAspectRatio = false;
		View.PostProcessBlendWeight = 1;
		auto& PP = View.PostProcessSettings;
		PP.bOverride_AutoExposureMethod = true;
		PP.AutoExposureMethod = AEM_Manual;
		PP.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
		PP.AutoExposureApplyPhysicalCameraExposure = false;
		PP.bOverride_AutoExposureBias = true;
		PP.AutoExposureBias = 0.f;
		return View;
	}
}

void ADskViewSplitHUD::DrawHUD()
{
	Super::DrawHUD();
	if (!Canvas || !UE::DreamSkill::Tests::SplitView::Enabled()) { return; }
	++DrawCount;
	const bool bFirst = GetOwningPlayerController() == GetWorld()->GetFirstPlayerController();
	const FLinearColor Accent = bFirst ? FLinearColor(.07f, .81f, 1.f) : FLinearColor(1.f, .62f, .13f);
	const FLinearColor Ink(.008f, .018f, .035f, .88f);
	DrawRect(Ink, 24, 22, 225, 55);
	DrawRect(Accent, 24, 22, 4, 55);
	DrawText(bFirst ? TEXT("P1    /    CASTER") : TEXT("P2    /    OBSERVER"), FLinearColor::White, 42, 29, GEngine->GetMediumFont(), 1.15f);
	for (int32 I = 0; I < 12; ++I) { DrawRect(I < 10 ? Accent : FLinearColor(.18f, .20f, .26f), 42 + 16 * I, 59, 13, 5); }
	const float X = Canvas->SizeX * .5f, Y = Canvas->SizeY * .5f;
	for (int32 Sign : {-1, 1})
	{
		DrawLine(X + Sign * 5, Y, X + Sign * 14, Y, FLinearColor::White, 1.5f);
		DrawLine(X, Y + Sign * 5, X, Y + Sign * 14, FLinearColor::White, 1.5f);
	}
}

struct FDskSplitProbe : TSharedFromThis<FDskSplitProbe>
{
	struct FSeat
	{
		TWeakObjectPtr<APlayerController> Player;
		TWeakObjectPtr<APawn> Pawn;
		TWeakObjectPtr<ADskViewSplitHUD> Hud;
		TWeakObjectPtr<AActor> Previous;
		TWeakObjectPtr<ACameraActor> Base;
		int32 Draws = 0;
		double Mean = 0;
	};

	FSeat Seats[2];
	TWeakObjectPtr<UGameInstance> Instance;
	TWeakObjectPtr<ULocalPlayer> Added;
	TWeakObjectPtr<AActor> Stage, OverrideActor;
	FDreamSkillLocalView Local;
	FDreamSkillActionHandle Handle{FGuid::NewGuid(), FGuid::NewGuid(), TEXT("StarOcean"), 1, 1};
	FDreamSkillViewSpec Spec;
	FDelegateHandle Delegate;
	FString Folder, Trace, Error;
	TArray<FColor> Baseline, Exposure;
	FIntPoint Extent = FIntPoint::ZeroValue;
	double Deadline = FPlatformTime::Seconds() + 90., Ready = 0;
	int32 Phase = 0, Frames = 0;
	bool bWaiting = false, bCaptured = false, bStopped = false;

	bool Start(UWorld& World)
	{
		if (!FApp::CanEverRender() || !World.GetGameViewport() || !World.GetGameInstance() || World.GetGameInstance()->GetNumLocalPlayers() != 1)
		{
			Error = TEXT("Expected a rendering standalone viewport and exactly one initial local player.");
			return false;
		}
		Instance = World.GetGameInstance();
		Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("DreamSkillSplitView") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
		if (!IFileManager::Get().MakeDirectory(*Folder, true)) { Error = TEXT("Cannot create evidence folder."); return false; }
		UE_LOG(LogTemp, Display, TEXT("DSKSPLIT START directory=%s"), *Folder);
		Added = Instance->CreateLocalPlayer(1, Error, true);
		if (!Added.IsValid()) { if (Error.IsEmpty()) { Error = TEXT("Second local player failed."); } return false; }
		World.GetGameViewport()->LayoutPlayers();
		Stage = World.SpawnActor<AActor>();
		if (!Stage.IsValid() || !UE::DreamSkill::Tests::SplitView::BuildScene(*Stage.Get()))
		{
			Error = TEXT("Engine basic shapes unavailable.");
			return false;
		}
		const auto View = UE::DreamSkill::Tests::SplitView::Camera(false);
		for (int32 I = 0; I < 2; ++I)
		{
			auto& Seat = Seats[I];
			auto* PC = Instance->GetLocalPlayerByIndex(I)->GetPlayerController(&World);
			if (!PC || !PC->IsLocalPlayerController() || !PC->GetPawn() || !PC->PlayerCameraManager || !PC->GetHUD<ADskViewSplitHUD>())
			{
				Error = FString::Printf(TEXT("Player %d requires a local pawn, camera and probe HUD."), I);
				return false;
			}
			Seat.Player = PC;
			Seat.Pawn = PC->GetPawn();
			Seat.Hud = PC->GetHUD<ADskViewSplitHUD>();
			Seat.Previous = PC->GetViewTarget();
			Seat.Base = World.SpawnActor<ACameraActor>(View.Location, View.Rotation);
			if (!Seat.Base.IsValid()) { Error = TEXT("Cannot spawn baseline camera."); return false; }
			auto* Component = Seat.Base->GetCameraComponent();
			Component->SetFieldOfView(View.FOV);
			Component->SetAspectRatio(View.AspectRatio);
			Component->SetConstraintAspectRatio(false);
			Component->PostProcessSettings = View.PostProcessSettings;
			Component->SetPostProcessBlendWeight(1.f);
			PC->SetViewTarget(Seat.Base.Get());
		}
		Spec.bEnabled = Spec.bBlockMove = Spec.bBlockLook = Spec.bHideHUD = true;
		Spec.Mode = EDreamSkillViewMode::Override;
		Spec.EnterMs = 350;
		Spec.ReturnMs = 2750;
		Spec.RecoverMs = 3400;
		Spec.FadeMs = 100;
		Spec.Exposure = -1.5f;
		if (!Spec.Validate(3600, Error)) { return false; }
		Delegate = UGameViewportClient::OnScreenshotCaptured().AddSP(AsShared(), &FDskSplitProbe::Captured);
		Ready = FPlatformTime::Seconds() + 1.5;
		Trace = TEXT("phase,player,controller,pawn,camera,x,y,z,pitch,yaw,fov,aspect,exposure_ev,hud,hud_draws,block_move,block_look,move_delta,yaw_delta,left,top,width,height,mean_luma,delta_baseline,delta_exposure,passed\n");
		return true;
	}

	void Captured(int32 Width, int32 Height, const TArray<FColor>& Pixels);
	void Update(UWorld& World);
	void Finish(bool bExit);
};

void FDskSplitProbe::Captured(int32 Width, int32 Height, const TArray<FColor>& Pixels)
{
	using namespace UE::DreamSkill::Tests::SplitView;
	if (!bWaiting || bStopped) { return; }
	bWaiting = false;
	bCaptured = true;
	if (Width < 640 || Height < 360 || int64(Width) * Height != Pixels.Num() || (Phase && Extent != FIntPoint(Width, Height)))
	{
		Error = TEXT("The game viewport changed size or did not produce a usable SDR frame.");
		return;
	}
	Extent = FIntPoint(Width, Height);
	TArray64<uint8> Bytes;
	FImageUtils::PNGCompressImageArray(Width, Height, Pixels, Bytes);
	const FString File = Folder / (FString(Phases[Phase]) + TEXT(".png"));
	if (Bytes.IsEmpty() || !FFileHelper::SaveArrayToFile(Bytes, *File, &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
	{
		Error = TEXT("Cannot save viewport frame.");
		return;
	}
	const bool bActive = Phase == 1 || Phase == 2;
	if (!Instance.IsValid() || Instance->GetNumLocalPlayers() != 2 || !Added.IsValid()
		|| Instance->GetLocalPlayerByIndex(1) != Added.Get() || Local.IsActive() != bActive
		|| (Phase == 3 && OverrideActor.IsValid()) || Seats[0].Player == Seats[1].Player || Seats[0].Pawn == Seats[1].Pawn)
	{
		Error = TEXT("Local player, pawn or view ownership changed.");
		return;
	}
	FIntRect Rects[2];
	for (int32 I = 0; I < 2; ++I)
	{
		const auto* User = Instance->GetLocalPlayerByIndex(I);
		const auto End = User->Origin + User->Size;
		Rects[I] = FIntRect(FMath::RoundToInt(User->Origin.X * Width), FMath::RoundToInt(User->Origin.Y * Height),
			FMath::RoundToInt(End.X * Width), FMath::RoundToInt(End.Y * Height));
		const auto& Rect = Rects[I];
		if (Rect.Min.X < 0 || Rect.Min.Y < 0 || Rect.Max.X > Width || Rect.Max.Y > Height
			|| Rect.Width() < 160 || Rect.Height() < 120 || FMath::Abs(Rect.Area() * 2 - Pixels.Num()) > FMath::Max(Width, Height))
		{
			Error = TEXT("Expected two half-size local views. Check that the host enables split screen.");
			return;
		}
	}
	if (Rects[0].Intersect(Rects[1])) { Error = TEXT("Local viewport rectangles overlap."); return; }

	if (!Phase) { Baseline = Pixels; }
	if (Phase == 1) { Exposure = Pixels; }
	for (int32 I = 0; I < 2; ++I)
	{
		auto& Seat = Seats[I];
		const auto* User = Instance->GetLocalPlayerByIndex(I);
		auto* PC = Seat.Player.Get();
		if (!PC || !Seat.Hud.IsValid() || !Seat.Pawn.IsValid() || !Seat.Base.IsValid() || !PC->PlayerCameraManager
			|| PC->GetHUD() != Seat.Hud.Get() || PC->GetPawn() != Seat.Pawn.Get() || PC->GetLocalPlayer() != User)
		{
			Error = TEXT("The original player, pawn, camera manager or HUD disappeared.");
			return;
		}
		const bool bLocal = bActive && I == 0;
		const auto Expected = Camera(bLocal && Phase == 2);
		const auto& POV = PC->PlayerCameraManager->GetCameraCacheView();
		const float Bias = POV.PostProcessSettings.AutoExposureBias;
		const int32 Draws = Seat.Hud->DrawCount - Seat.Draws;
		// Exercise the engine's actual input accumulation paths, then undo this probe's input before the next tick.
		const FVector Movement = Seat.Pawn->GetPendingMovementInputVector();
		const FRotator Rotation = PC->RotationInput;
		Seat.Pawn->AddMovementInput(FVector::ForwardVector, 1.f);
		PC->AddYawInput(1.f);
		const double Move = (Seat.Pawn->GetPendingMovementInputVector() - Movement).Size();
		const double Yaw = PC->RotationInput.Yaw - Rotation.Yaw;
		Seat.Pawn->AddMovementInput(FVector::ForwardVector, -1.f);
		PC->RotationInput = Rotation;
		const bool bState = PC->GetViewTarget() == (bLocal ? OverrideActor.Get() : Seat.Base.Get())
			&& POV.Location.Equals(Expected.Location, .1) && POV.Rotation.Equals(Expected.Rotation, .1)
			&& !POV.bConstrainAspectRatio && FMath::IsNearlyEqual(POV.AspectRatio, Expected.AspectRatio, .001f)
			&& FMath::IsNearlyEqual(POV.FOV, Expected.FOV, .1f) && POV.PostProcessSettings.bOverride_AutoExposureBias
			&& FMath::IsNearlyEqual(Bias, bLocal ? Spec.Exposure : 0.f, .01f)
			&& PC->IsMoveInputIgnored() == bLocal && PC->IsLookInputIgnored() == bLocal
			&& FMath::IsNearlyZero(Move) == bLocal && FMath::IsNearlyZero(Yaw) == bLocal
			&& Seat.Pawn->GetPendingMovementInputVector().Equals(Movement, .001)
			&& bool(Seat.Hud->bShowHUD) == !bLocal && (bLocal ? Draws == 0 : Draws > 0);

		// Compare the same interior crop of each player's actual viewport. Exclude the HUD banner and seam.
		auto Luma = [](const FColor& C) { return (54. * C.R + 183. * C.G + 19. * C.B) / 256.; };
		const FIntRect& Rect = Rects[I];
		const FIntPoint Border(Rect.Width() / 5, Rect.Height() / 4);
		double Mean = 0., Delta = 0., LensDelta = 0.;
		int32 Count = 0;
		for (int32 Y = Rect.Min.Y + Border.Y; Y < Rect.Max.Y - Border.Y; ++Y)
		{
			for (int32 X = Rect.Min.X + Border.X; X < Rect.Max.X - Border.X; ++X)
			{
				const int32 Index = Y * Width + X;
				const double Value = Luma(Pixels[Index]);
				Mean += Value;
				Delta += FMath::Abs(Value - Luma(Baseline[Index]));
				if (Phase >= 2) { LensDelta += FMath::Abs(Value - Luma(Exposure[Index])); }
				++Count;
			}
		}
		Mean /= Count;
		Delta /= Count;
		LensDelta /= Count;
		if (!Phase) { Seat.Mean = Mean; }
		const bool bImage = Mean > 2. && (bLocal ? (Phase == 1 ? Mean < Seat.Mean - 3. : LensDelta > 5.) : Delta < 4.);
		const FString Row = FString::Printf(TEXT("%s,%d,%s,%s,%s,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.4f,%.3f,%d,%d,%d,%d,%.3f,%.3f,%d,%d,%d,%d,%.3f,%.3f,%.3f,%d"),
			Phases[Phase], I + 1, *PC->GetName(), *Seat.Pawn->GetName(), *GetNameSafe(PC->GetViewTarget()),
			POV.Location.X, POV.Location.Y, POV.Location.Z, POV.Rotation.Pitch, POV.Rotation.Yaw, POV.FOV, POV.AspectRatio, Bias,
			int32(Seat.Hud->bShowHUD), Draws, int32(PC->IsMoveInputIgnored()), int32(PC->IsLookInputIgnored()),
			Move, Yaw, Rect.Min.X, Rect.Min.Y, Rect.Width(), Rect.Height(), Mean, Delta, LensDelta, int32(bState && bImage));
		Trace += Row + TEXT("\n");
		UE_LOG(LogTemp, Display, TEXT("DSKSPLIT SAMPLE %s"), *Row);
		if ((!bState || !bImage) && Error.IsEmpty())
		{
			Error = FString::Printf(TEXT("%s P%d failed state=%d pixels=%d."), Phases[Phase], I + 1, int32(bState), int32(bImage));
		}
	}
}

void FDskSplitProbe::Update(UWorld& World)
{
	using namespace UE::DreamSkill::Tests::SplitView;
	if (bStopped) { return; }
	const double Now = FPlatformTime::Seconds();
	if (Now >= Deadline) { Error = TEXT("Timed out waiting for the viewport or screenshot callback."); }
	if (!Error.IsEmpty()) { Finish(true); return; }
	if (!Instance.IsValid())
	{
		if (!World.GetGameViewport() || !World.GetGameViewport()->Viewport || !World.GetFirstPlayerController()) { return; }
		if (!Start(World)) { Finish(true); }
		return;
	}
	if (bCaptured)
	{
		bCaptured = false;
		++Phase;
		if (Phase == UE_ARRAY_COUNT(Phases)) { Finish(true); return; }
		for (auto& Seat : Seats) { Seat.Draws = Seat.Hud.IsValid() ? Seat.Hud->DrawCount : 0; }
		Frames = 0;
		Ready = Now + .45;
		if (Phase == 1)
		{
			if (!Local.Begin(Seats[0].Player.Get(), Handle, Spec, Error)) { Finish(true); return; }
			OverrideActor = Local.CameraActor();
			if (Local.OriginalTarget() != Seats[0].Base.Get()) { Error = TEXT("Original player camera not retained."); }
		}
		if (Phase == 3)
		{
			// The viewer skips during the shot, before ReturnMs and RecoverMs.
			Local.End(Handle);
			if (Local.IsActive() || Local.Sample(Handle, 1800, Camera(true))) { Error = TEXT("Late camera sample survived skip."); }
		}
	}
	if (Phase == 1 || Phase == 2)
	{
		if (!Local.Sample(Handle, Phase == 1 ? 600 : 1600, Camera(Phase == 2))) { Error = TEXT("Live shot sampling failed."); }
	}
	if (!Error.IsEmpty()) { Finish(true); return; }
	if (++Frames < 16 || Now < Ready || bWaiting || FScreenshotRequest::IsScreenshotRequested()) { return; }
	bWaiting = true;
	FScreenshotRequest::RequestScreenshot(false, true);
}

void FDskSplitProbe::Finish(bool bExit)
{
	if (bStopped) { return; }
	bStopped = true;
	if (Delegate.IsValid()) { UGameViewportClient::OnScreenshotCaptured().Remove(Delegate); }
	Local.End(Handle);
	if (!bExit) { return; } // World teardown owns the remaining actors.
	for (auto& Seat : Seats)
	{
		if (Seat.Player.IsValid() && Seat.Previous.IsValid() && Seat.Player->GetViewTarget() == Seat.Base.Get())
		{
			Seat.Player->SetViewTarget(Seat.Previous.Get());
		}
		if (Seat.Base.IsValid()) { Seat.Base->Destroy(); }
	}
	if (Stage.IsValid()) { Stage->Destroy(); }
	if (Instance.IsValid() && Added.IsValid() && Instance->GetLocalPlayers().Contains(Added.Get()))
	{
		Instance->RemoveLocalPlayer(Added.Get());
	}
	const int32 Count = Instance.IsValid() ? Instance->GetNumLocalPlayers() : 0;
	if (Error.IsEmpty() && (Count != 1 || Local.IsActive() || OverrideActor.IsValid())) { Error = TEXT("Cleanup did not restore a single player."); }
	if (!Folder.IsEmpty() && !FFileHelper::SaveStringToFile(Trace, *(Folder / TEXT("views.csv")),
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
	{
		Error += TEXT(" Cannot write views.csv.");
	}
	if (Error.IsEmpty())
	{
		UE_LOG(LogTemp, Display, TEXT("DSKSPLIT PASS captures=%d playersAfter=%d active=%d folder=%s"), Phase, Count, int32(Local.IsActive()), *Folder);
	}
	else { UE_LOG(LogTemp, Error, TEXT("DSKSPLIT FAIL %s folder=%s"), *Error, *Folder); }
	FPlatformMisc::RequestExitWithStatus(false, Error.IsEmpty() ? 0 : 1);
}

ADskViewSplitMode::ADskViewSplitMode(const FObjectInitializer& Init) : Super(Init)
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	if (UE::DreamSkill::Tests::SplitView::Enabled())
	{
		DefaultPawnClass = APawn::StaticClass();
		HUDClass = ADskViewSplitHUD::StaticClass();
	}
}

void ADskViewSplitMode::BeginPlay()
{
	Super::BeginPlay();
	if (!UE::DreamSkill::Tests::SplitView::Enabled() || GetNetMode() != NM_Standalone || !GetWorld()->IsGameWorld()
		|| GetWorld()->GetMapName() != TEXT("Entry")) { return; }
	Probe = MakeShared<FDskSplitProbe>();
	SetActorTickEnabled(true);
}

void ADskViewSplitMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (Probe) { Probe->Update(*GetWorld()); }
}

void ADskViewSplitMode::EndPlay(const EEndPlayReason::Type Reason)
{
	if (Probe) { Probe->Finish(false); Probe.Reset(); }
	Super::EndPlay(Reason);
}
