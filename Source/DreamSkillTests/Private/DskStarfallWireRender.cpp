// Copyright DreamMoon. All Rights Reserved.

#include "DskStarfallWireRender.h"

#if DSK_WITH_REALM && DSK_WITH_STAGE
#include "DreamRealmActorsSubsystem.h"
#include "DreamRealmSubsystem.h"
#include "DreamRealmViewSubsystem.h"
#include "DreamSkillPresentationComponent.h"
#include "DskStarfallEffects.h"
#include "Animation/AnimSequence.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DynamicRHI.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ImageUtils.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace UE::DreamSkill::Tests::StarfallWire
{
	// Match the independent DskSpaceRenderProbe scene and foreground acceptance thresholds.
	struct FStarfallPixels
	{
		int32 N = 0, Armor = 0, Blade = 0, Blue = 0, Lit = 0;
		double Mean = 0.;
		explicit FStarfallPixels(const TArray<FColor>& Pixels)
		{
			N = Pixels.Num();
			for (const FColor P : Pixels)
			{
				Armor += int32(P.G > 55 && P.G > 1.15 * P.R && P.G > 1.04 * P.B);
				Blade += int32(P.R > 125 && P.R > 1.7 * P.G && P.R > 1.5 * P.B);
				Blue += int32(P.B > 35 && P.B > 1.18 * P.R && P.B > 1.1 * P.G);
				const double Light = .2126 * P.R + .7152 * P.G + .0722 * P.B;
				Lit += int32(Light > 60.);
				Mean += Light;
			}
			Mean /= FMath::Max(1, N);
		}
		bool Scene() const { return Lit > N / 300 && Blue > N / 35 && Mean > 4.; }
		bool Complete() const { return Scene() && Armor > N / 3500 && Blade > N / 18000; }
	};

	static bool Save(const FString& Path, int32 Width, int32 Height, TArray<FColor> Pixels)
	{
		if (!Width || !Height || Pixels.Num() != int64(Width) * Height) { return false; }
		for (auto& Color : Pixels) { Color.A = 255; }
		TArray64<uint8> Encoded;
		FImageUtils::PNGCompressImageArray(Width, Height, Pixels, Encoded);
		return !Encoded.IsEmpty() && FFileHelper::SaveArrayToFile(Encoded, *Path, &IFileManager::Get(), FILEWRITE_NoReplaceExisting);
	}

	static void Grade(int32 Ms, FMinimalViewInfo& Camera)
	{
		Camera.PostProcessBlendWeight = 1.f;
		auto& PP = Camera.PostProcessSettings;
		PP.bOverride_AutoExposureMethod = true;
		PP.AutoExposureMethod = AEM_Manual;
		PP.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
		PP.AutoExposureApplyPhysicalCameraExposure = false;
		PP.bOverride_AutoExposureBias = true;
		PP.AutoExposureBias = -1.25f;
		PP.bOverride_DepthOfFieldFstop = true;
		PP.DepthOfFieldFstop = 5.6f;
		PP.bOverride_BloomIntensity = true;
		PP.BloomIntensity = Ms >= 2600 ? .78f : .44f;
		PP.bOverride_MotionBlurAmount = true;
		PP.MotionBlurAmount = 0.f;
	}
}

// Construct FScenery only where the strong mesh, material and animation types are complete.
FDskStarfallWireRender::FDskStarfallWireRender() = default;
FDskStarfallWireRender::~FDskStarfallWireRender() = default;

bool FDskStarfallWireRender::HostIntact() const
{
	return Main.IsValid() && Game.IsValid() && Player.IsValid() && Viewer.IsValid() && Hero.IsValid() && Playback.IsValid() &&
		Main->GetNetMode() == NM_Client && Main->GetNetDriver() && Main->GetGameInstance() == Game.Get() &&
		Game->GetWorld() == Main.Get() && Game->GetNumLocalPlayers() == 1 && Player->GetPlayerController(Main.Get()) == Viewer.Get() &&
		Viewer->GetWorld() == Main.Get() && Viewer->GetPawn() == Pawn.Get() && Viewer->GetLocalPlayer() == Player.Get() &&
		Hero->GetWorld() == Main.Get() && Hero->GetActorLocation().Equals(UE::DreamSkill::Tests::RealmProbe::Ground, .01) &&
		Realms.IsValid() && Views.IsValid() && Actors.IsValid() && Base.IsValid() && Arena.IsValid();
}

bool FDskStarfallWireRender::Warm(APlayerController& PC, UDreamSkillPresentationComponent& Show, FString& Error)
{
	using namespace UE::DreamSkill::Tests::RealmProbe;
	Deadline = FPlatformTime::Seconds() + 85.;
	Viewer = &PC;
	Main = PC.GetWorld();
	Game = Main->GetGameInstance();
	Pawn = PC.GetPawn();
	Player = PC.GetLocalPlayer();
	Playback = &Show;
	Hero = Show.GetOwner();
	Original = PC.GetViewTarget();
	if (!FApp::CanEverRender() || !GDynamicRHI || !FString(GDynamicRHI->GetName()).Contains(TEXT("D3D12")) ||
		!Game.IsValid() || !Player.IsValid() || !Main->GetGameViewport() || !Main->GetGameViewport()->Viewport || !Hero.IsValid())
	{
		Error = TEXT("Expected a D3D12 client with a local viewport.");
		return false;
	}
	Realms = Game->GetSubsystem<UDreamRealmSubsystem>();
	Actors = Game->GetSubsystem<UDreamRealmActorsSubsystem>();
	Views = Game->GetSubsystem<UDreamRealmViewSubsystem>();
	if (!Realms.IsValid() || !Views.IsValid() || !Actors.IsValid() || Realms->GetStats().Active || Realms->GetStats().Pending ||
		Views->NumViews() || Actors->NumActors()) { Error = TEXT("Client realm subsystems unavailable or occupied."); return false; }
	Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("StarfallWire") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (!IFileManager::Get().MakeDirectory(*Folder, true)) { Error = TEXT("Evidence directory unavailable."); return false; }
	UE_LOG(LogTemp, Display, TEXT("STARWIRE CLIENT PREWARM rhi=%s folder=%s"), GDynamicRHI->GetName(), *Folder);
	if (!Scenery.Load(Error) || !Scenery.Dress(*Hero.Get(), Error)) { return false; }
	Arena = Scenery.Build(*Main.Get(), false);
	const FVector At = Ground + FVector(280,525,220);
	auto* Camera = Main->SpawnActor<ACameraActor>(At, (Ground + FVector(0,0,99) - At).Rotation());
	Base = Camera;
	if (!HostIntact()) { Error = TEXT("Local scenery or host identity check failed."); return false; }
	auto* Lens = Camera->GetCameraComponent();
	Lens->SetFieldOfView(56);
	Lens->SetConstraintAspectRatio(false);
	auto& PP = Lens->PostProcessSettings;
	PP.bOverride_AutoExposureMethod = true;
	PP.AutoExposureMethod = AEM_Manual;
	PP.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	PP.AutoExposureApplyPhysicalCameraExposure = false;
	PP.bOverride_AutoExposureBias = true;
	PP.AutoExposureBias = -.4f;
	Lens->SetPostProcessBlendWeight(1.f);
	PC.SetViewTarget(Camera);
	Listener = UGameViewportClient::OnScreenshotCaptured().AddSP(AsShared(), &FDskStarfallWireRender::Captured);
	if (FParse::Param(FCommandLine::Get(), TEXT("DreamSkillPerformance")) &&
		!UE::DreamSkill::Tests::Starfall::BindEffects(Show, Error)) { return false; }
	Show.Actors.Add(TEXT("Hero"), Hero.Get());
	FDreamSkillSpaceBinding Binding;
	Binding.Mesh = Scenery.Body;
	Binding.Weapon = Scenery.Weapon;
	Binding.SourceToRealm = FTransform(-Ground);
	Binding.Grade = UE::DreamSkill::Tests::StarfallWire::Grade;
	const TWeakPtr<FDskStarfallWireRender> Weak = AsShared();
	Binding.BuildScene = [Weak](UWorld& World, AActor& Actor)
	{
		const auto Self = Weak.Pin();
		if (!Self || !Self->HostIntact() || &World == Self->Main.Get() || Actor.GetWorld() != &World ||
			World.GetGameInstance() || World.GetFirstPlayerController() || World.GetNetDriver() || World.GetAuthGameMode()) { return false; }
		Self->Proxy = &Actor;
		return Self->Scenery.Build(World, true) != nullptr;
	};
	Binding.AcceptFrame = [Weak](UTextureRenderTarget2D& Image, AActor& Actor)
	{
		const auto Self = Weak.Pin();
		return Self && Self->Accept(Image, Actor);
	};
	if (!Show.BindSpace(&PC, TEXT("StarOcean"), Binding) || !Show.PrewarmSpace(&PC, TEXT("Ultimate"), TEXT("Cast")))
	{
		Error = TEXT("Prewarm failed: ") + Show.SpaceStatus(&PC).Reason;
		return false;
	}
	return true;
}

bool FDskStarfallWireRender::Accept(UTextureRenderTarget2D& Texture, AActor& Actor)
{
	using namespace UE::DreamSkill::Tests::StarfallWire;
	if (!HostIntact() || Proxy.Get() != &Actor || Actor.GetWorld() == Main.Get()) { return false; }
	++Checks;
	auto* Body = Cast<UPoseableMeshComponent>(Actor.GetRootComponent());
	auto* Weapon = Actor.FindComponentByClass<UStaticMeshComponent>();
	if (!Body || !Weapon || Body->GetSkinnedAsset() != Scenery.Manny.Get() || !Body->IsRegistered() || !Weapon->IsRegistered() ||
		Weapon->GetAttachParent() != Body || Weapon->GetAttachSocketName() != TEXT("hand_r") || Weapon->GetStaticMesh() != Scenery.Cone.Get())
	{
		Failure = TEXT("Visual proxy is missing the mannequin or weapon.");
		return false;
	}
#if UE_WITH_PSO_PRECACHING
	if (Body->IsPSOPrecaching() || Weapon->IsPSOPrecaching()) { return false; }
#endif
	TArray<FColor> Pixels;
	auto* Resource = Texture.GameThread_GetRenderTargetResource();
	if (!Resource || !Resource->ReadPixels(Pixels) || Pixels.Num() != Texture.SizeX * Texture.SizeY) { return false; }
	const FStarfallPixels Image(Pixels);
	if (Checks <= 2 || Checks % 30 == 0 || Image.Complete())
	{
		UE_LOG(LogTemp, Display, TEXT("STARWIRE CLIENT CANDIDATE attempt=%d armor=%d blade=%d blue=%d lit=%d luma=%.2f accepted=%d"),
			Checks, Image.Armor, Image.Blade, Image.Blue, Image.Lit, Image.Mean, int32(Image.Complete()));
	}
	if (!Image.Complete()) { return false; }
	bAccepted = Save(Folder / TEXT("first.png"), Texture.SizeX, Texture.SizeY, MoveTemp(Pixels));
	if (!bAccepted) { Failure = TEXT("Could not save accepted first frame."); }
	return bAccepted;
}

bool FDskStarfallWireRender::Ready(FString& Error)
{
	if (!HostIntact()) { Error = TEXT("Lost host during prewarm."); return false; }
	Playback->PumpSpaces();
	const auto S = Playback->SpaceStatus(Viewer.Get());
	UE_LOG(LogTemp, Display, TEXT("STARWIRE CLIENT READY ready=%d accepted=%d ms=%.2f checks=%d serial=%llu fallback=%d reason=%s"),
		int32(S.bReady), int32(bAccepted), S.ReadyMs, Checks, S.Serial, int32(S.bFallback), *S.Reason);
	Error = TEXT("Missing validated first frame. ") + S.Reason;
	return bAccepted && S.bReady && S.Serial && !S.bFallback && !S.bShown && Proxy.IsValid();
}

bool FDskStarfallWireRender::Inspect(const FDreamSkillActionHandle& Handle, int32 Ms, bool bSkipped, FString& Error)
{
	if (!HostIntact()) { Error = TEXT("Main-world identity changed."); return false; }
	Execution = Handle.ExecutionId;
	const bool bInside = Ms >= 350 && Ms < 2750 && !bSkipped;
	const bool bOut = Ms >= 2750 || bSkipped;
	const auto S = Playback->SpaceStatus(Viewer.Get());
	if (FParse::Param(FCommandLine::Get(), TEXT("DreamSkillPerformance")))
	{
		const auto FX = Playback->EffectStatus(Viewer.Get());
		UE_LOG(LogTemp, Display, TEXT("STARWIRE CLIENT FX cast=%s at=%d skipped=%d systems=%d lights=%d slots=%d filters=%d voices=%d"),
			*Execution.ToString(), Ms, int32(bSkipped), FX.Particles, FX.Lights, FX.MaterialSlots, FX.Screen, FX.Voices);
		if (((bSkipped || Ms >= 3400) && FX.Num()) ||
			(!bSkipped && Ms == 1200 && (FX.Particles != 2 || FX.Lights != 2 || !FX.MaterialSlots || FX.Screen != 1)) ||
			(!bSkipped && Ms == 2800 && (FX.Particles != 1 || FX.Lights != 1 || FX.MaterialSlots || FX.Screen != 2)))
		{
			Error = TEXT("Visual resources did not follow the local policy.");
			return false;
		}
	}
	UE_LOG(LogTemp, Display, TEXT("STARWIRE CLIENT RENDER cast=%s at=%d skip=%d shown=%d taken=%d fallback=%d released=%d matched=%d ")
		TEXT("shows=%d hides=%d active=%d views=%d proxies=%d bytes=%lld captures=%d serial=%llu reason=%s"),
		*Execution.ToString(), Ms, int32(bSkipped), int32(S.bShown), int32(S.bTaken), int32(S.bFallback), int32(S.bReleased),
		int32(S.bMatched), S.Shows, S.Hides, Realms->GetStats().Active, Views->NumViews(), Actors->NumActors(),
		Views->GetTargetBytes(), S.Captures, S.Serial, *S.Reason);
	if (S.Handle != Handle || S.bFallback || S.bShown != bInside || S.bReleased != bOut ||
		(bInside && (!S.bTaken || !S.bHostDirector || !S.bRealmDirector || !Playback->SpaceOutput(Viewer.Get()) ||
			!Proxy.IsValid() || S.Size != FIntPoint(960,540) || Views->NumViews() != 1 || Realms->GetStats().Active != 1 ||
			Views->GetTargetBytes() != 960 * 540 * 4)) ||
		(bOut && (S.Shows != 1 || S.Hides != 1 || (!bSkipped && !S.bMatched))))
	{
		Error = TEXT("Unexpected hybrid view, generation or return pose. ") + S.Reason;
		return false;
	}
	if (bOut && Ms >= 3400 && (Realms->GetStats().Active || Realms->GetStats().Pending || Actors->NumActors() ||
		Views->NumViews() || Views->GetTargetBytes() || Playback->SpaceOutput(Viewer.Get())))
	{
		Error = TEXT("Leaked realm or viewer resource after release.");
		return false;
	}
	if (Ms == 350 || Ms == 1200 || Ms == 2600 || Ms == 2750)
	{
		CaptureAt = Ms;
		bExpectRealm = bInside;
		Wait = 0;
	}
	if (Ms == 3600 && Shots != 4) { Error = TEXT("Missing viewport screenshots."); return false; }
	return true;
}

void FDskStarfallWireRender::Captured(int32 Width, int32 Height, const TArray<FColor>& Pixels)
{
	using namespace UE::DreamSkill::Tests::StarfallWire;
	if (!bCapturePending) { return; }
	bCapturePending = false;
	const FStarfallPixels Image(Pixels);
	UE_LOG(LogTemp, Display, TEXT("STARWIRE CLIENT SCREEN cast=%s at=%d realm=%d expected=%d size=%dx%d blue=%d lit=%d luma=%.2f"),
		*Execution.ToString(), CaptureAt, int32(Image.Scene()), int32(bExpectRealm), Width, Height, Image.Blue, Image.Lit, Image.Mean);
	if (Image.Scene() != bExpectRealm || Image.Mean < 3. || Image.Lit < Image.N / 400 ||
		!Save(Folder / FString::Printf(TEXT("screen-%04d.png"), CaptureAt), Width, Height, Pixels))
	{
		Failure = TEXT("Viewport content did not match the viewer policy or PNG write failed.");
		return;
	}
	++Shots;
	CaptureAt = INDEX_NONE;
}

bool FDskStarfallWireRender::CanAdvance(FString& Error)
{
	if (Failure.IsEmpty() && (FPlatformTime::Seconds() > Deadline || !HostIntact())) { Failure = TEXT("Render timeout or host lost."); }
	if (!Failure.IsEmpty()) { Error = Failure; return false; }
	Playback->PumpSpaces();
	if (CaptureAt == INDEX_NONE) { return true; }
	if (!bCapturePending && ++Wait >= 5 && !FScreenshotRequest::IsScreenshotRequested())
	{
		bCapturePending = true;
		FScreenshotRequest::RequestScreenshot(false, true);
	}
	return false;
}

void FDskStarfallWireRender::Close()
{
	if (Listener.IsValid()) { UGameViewportClient::OnScreenshotCaptured().Remove(Listener); Listener.Reset(); }
	if (Viewer.IsValid() && Original.IsValid() && Viewer->GetViewTarget() == Base.Get()) { Viewer->SetViewTarget(Original.Get()); }
	if (Hero.IsValid()) { Hero->Destroy(); }
	if (Base.IsValid()) { Base->Destroy(); }
	if (Arena.IsValid()) { Arena->Destroy(); }
}
#endif
