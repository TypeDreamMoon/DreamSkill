// Copyright DreamMoon. All Rights Reserved.

#include "DskSpaceRenderProbe.h"
#include "DskTestExamples.h"

#if DSK_WITH_REALM && DSK_WITH_STAGE
#include "DskSpaceRenderProbeScene.h"
#include "DskStarfallEffects.h"
#include "NiagaraComponent.h"
#include "Components/LightComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "DskGasFixture.h"
#include "DskStarfallTests.h"
#include "DskPublish.h"
#include "DreamRealmActorsSubsystem.h"
#include "DreamRealmSubsystem.h"
#include "DreamRealmViewSubsystem.h"
#include "DreamSkillCombatComponent.h"
#include "DreamSkillComponent.h"
#include "DreamSkillGASBackend.h"
#include "DreamSkillPresentationComponent.h"
#include "DreamSkillSpacePlayer.h"
#include "Animation/AnimSequence.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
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
#include "GameFramework/HUD.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameplayEffect.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "ImageUtils.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderTimer.h"
#include "UObject/UObjectIterator.h"
#include "UnrealClient.h"

namespace UE::DreamSkill::Tests::RealmProbe
{
	enum class ERun : uint8 { Cold, Warm, Budget, Skip, Reject, Short, Off, Isolated, Dual, Jump, Cancel, Reenter, Lost, Count };
	static constexpr const TCHAR* Names[] = {TEXT("Cold"), TEXT("Warm"), TEXT("Budget"), TEXT("Skip"), TEXT("Reject"), TEXT("Short"),
		TEXT("Off"), TEXT("Isolated"), TEXT("Dual"), TEXT("Jump"), TEXT("Cancel"), TEXT("Reenter"), TEXT("Lost")};
	static constexpr int32 Points[] = {0, 349, 350, 1200, 2600, 2749, 2750, 2775, 2800, 3400, 3600};
	static bool Enabled()
	{
		return FParse::Param(FCommandLine::Get(), TEXT("DreamSkillRealmProbe")) && FString(FApp::GetProjectName()) == TEXT("DreamStageTestHost")
			&& IsRunningGame() && !GIsEditor && !IsRunningCommandlet() && !IsRunningDedicatedServer();
	}

	struct FImageCheck
	{
		int32 Body = 0, Blade = 0, Blue = 0, Lit = 0, Count = 0;
		double Mean = 0;

		explicit FImageCheck(TConstArrayView<FColor> Pixels)
		{
			Count = Pixels.Num();
			for (const FColor P : Pixels)
			{
				// The green armor and orange blade have distinct signatures absent from the blue-violet set.
				Body += int32(P.G > 55 && P.G > 1.15 * P.R && P.G > 1.04 * P.B);
				Blade += int32(P.R > 125 && P.R > 1.7 * P.G && P.R > 1.5 * P.B);
				Blue += int32(P.B > 35 && P.B > 1.18 * P.R && P.B > 1.1 * P.G);
				const double Luma = .2126 * P.R + .7152 * P.G + .0722 * P.B;
				Lit += int32(Luma > 60.);
				Mean += Luma;
			}
			Mean /= FMath::Max(Count, 1);
		}
		bool Scene() const { return Lit > Count / 300 && Blue > Count / 35 && Mean > 4.; }
		bool Ready() const { return Scene() && Body > Count / 3500 && Blade > Count / 18000; }
	};

	static bool WritePNG(const FString& Path, FIntPoint Size, TArray<FColor> Pixels)
	{
		if (Size.X <= 0 || Size.Y <= 0 || int64(Size.X) * Size.Y != Pixels.Num()) { return false; }
		for (FColor& Pixel : Pixels) { Pixel.A = 255; }
		TArray64<uint8> Bytes;
		FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Bytes);
		return !Bytes.IsEmpty() && FFileHelper::SaveArrayToFile(Bytes, *Path, &IFileManager::Get(), FILEWRITE_NoReplaceExisting);
	}

	struct FFrameCosts
	{
		double GT = 0., RT = 0., GPU = 0., Peak = 0.;
		int32 Frames = 0, GpuFrames = 0;
		void Sample()
		{
			const double Game = FPlatformTime::ToMilliseconds64(GGameThreadTime);
			const double Render = FPlatformTime::ToMilliseconds64(GRenderThreadTime);
			const double Video = FPlatformTime::ToMilliseconds64(RHIGetGPUFrameCycles());
			GT += Game;
			RT += Render;
			GPU += Video;
			Peak = FMath::Max(Peak, Game);
			++Frames;
			GpuFrames += int32(Video > 0.);
		}
	};
}

struct FDskRealmProbe : TSharedFromThis<FDskRealmProbe>
{
	using ERun = UE::DreamSkill::Tests::RealmProbe::ERun;
	using FCosts = UE::DreamSkill::Tests::RealmProbe::FFrameCosts;
	UE::DreamSkill::Tests::RealmProbe::FScenery Scenery;
	TStrongObjectPtr<UDreamSkillSet> Set;
	TWeakObjectPtr<APlayerController> Viewer;
	TWeakObjectPtr<ULocalPlayer> ExtraPlayer;
	TWeakObjectPtr<APlayerController> Peer;
	TWeakObjectPtr<AActor> PeerProxy;
	TWeakObjectPtr<APawn> Pawn;
	TWeakObjectPtr<UMaterialInterface> HeroMaterial;
	bool bPerformance = false, bControl = false;
	bool CheckEffects();
	TWeakObjectPtr<UGameInstance> Instance;
	TWeakObjectPtr<ACameraActor> Base;
	TWeakObjectPtr<AActor> Arena, Proxy, OriginalCamera;
	TWeakObjectPtr<ADskGasFighter> Hero, Enemy;
	TWeakObjectPtr<UDskStarfallVitals> Vitals;
	TWeakObjectPtr<UDreamSkillComponent> Host;
	TWeakObjectPtr<UDreamSkillGASBackend> Backend;
	TWeakObjectPtr<UDreamSkillPresentationComponent> Show;
	TWeakObjectPtr<UDreamRealmSubsystem> Realms;
	TWeakObjectPtr<UDreamRealmActorsSubsystem> Actors;
	TWeakObjectPtr<UDreamRealmViewSubsystem> Views;
	FDreamSkillActionHandle Handle;
	FDelegateHandle Capture;
	ERun Run = ERun::Cold;
	const bool bFilm = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillRealmFrames"));
	enum class EPhase : uint8 { Start, Setup, Prepare, Play, Settle, Released, Done };
	EPhase Phase = EPhase::Start;
	FCosts Costs, Twin;
	struct FScreenPose
	{
		FTransform Camera, Blade;
		float FOV = 0;
		TArray<FTransform> Bones;
	};
	FScreenPose Previous;
	FString Folder, Trace, Error;
	double Deadline = FPlatformTime::Seconds() + 160., Started = 0., ReadyMs = 0., ReleaseAt = 0.;
	int32 Time = 0, Point = 0, Wait = 0, Checks = 0, Hits = 0, Marks = 0, Shots = 0, Runs = 0;
	int64 PeakBytes = 0;
	bool bWaiting = false, bCaptured = false, bAccepted = false, bSkipped = false, bPeerAccepted = false;
	int32 PeerChecks = 0;
	const TCHAR* Name() const { return UE::DreamSkill::Tests::RealmProbe::Names[int32(Run)]; }
	bool WantsRealm() const { return Run != ERun::Short && Run != ERun::Off; }
	bool ExpectedInside() const { return WantsRealm() && Run != ERun::Reject && Run != ERun::Jump && Time >= 350 && Time < 2750 && !bSkipped && !(Run == ERun::Lost && Time >= 1200); }
	bool Fail(const FString& Why) { if (Error.IsEmpty()) { Error = Why; } return false; }
	void Log(const FString& Text)
	{
		Trace += Text + TEXT("\n");
		UE_LOG(LogTemp, Display, TEXT("DSKREALM %s"), *Text);
	}
	bool Start(UWorld& World);
	bool Setup(UWorld& World);
	bool Accept(UTextureRenderTarget2D& Texture, AActor& Actor, bool bSecond);
	bool Hit(const FDreamSkillImpact& Impact);
	bool BeginCast();
	bool Step();
	bool Inspect();
	bool EntryCheck();
	bool CompareCut();
	void Budget(const FCosts& Sample, const TCHAR* Label);
	void Captured(int32 W, int32 H, const TArray<FColor>& Pixels);
	void Update(UWorld& World);
	void TeardownCast();
	void Finish(bool bExit);
};

bool FDskRealmProbe::Start(UWorld& World)
{
	using namespace UE::DreamSkill;
	using namespace UE::DreamSkill::Tests::RealmProbe;
	if (!FApp::CanEverRender() || !GDynamicRHI || !World.GetGameViewport() || !World.GetGameInstance()) { return Fail(TEXT("Rendering viewport required.")); }
	Viewer = World.GetFirstPlayerController();
	Instance = World.GetGameInstance();
	if (!Viewer.IsValid() || !Viewer->GetLocalPlayer() || !Viewer->GetHUD() || !Viewer->GetPawn() || !Viewer->PlayerCameraManager ||
		Instance->GetNumLocalPlayers() != 1) { return Fail(TEXT("Expected the standalone local player, HUD and pawn.")); }
	Pawn = Viewer->GetPawn();
	OriginalCamera = Viewer->GetViewTarget();
	Realms = Instance->GetSubsystem<UDreamRealmSubsystem>();
	Actors = Instance->GetSubsystem<UDreamRealmActorsSubsystem>();
	Views = Instance->GetSubsystem<UDreamRealmViewSubsystem>();
	if (!Realms.IsValid() || !Actors.IsValid() || !Views.IsValid() || Realms->GetStats().Active || Views->NumViews() || Actors->NumActors())
	{
		return Fail(TEXT("Independent DreamRealm subsystems must start empty."));
	}
	Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("DreamSkillRealmProbe") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (!IFileManager::Get().MakeDirectory(*Folder, true)) { return Fail(TEXT("Evidence directory unavailable.")); }
	Log(FString::Printf(TEXT("START RHI=%s folder=%s world=%s controller=%s pawn=%s"), GDynamicRHI->GetName(), *Folder,
		*World.GetName(), *Viewer->GetName(), *Pawn->GetName()));
	const double Load = FPlatformTime::Seconds();
	if (!Scenery.Load(Error)) { return false; }
	Compiler::FCompiledSet Compiled;
	TArray<Compiler::FIssue> Issues;
	UDreamSkillSet* Published = nullptr;
	const FString Path = UE::DreamSkill::Tests::ExampleRoot() / TEXT("Starfall/Starfall.dsks");
	if (!Compiler::CompileSet(Path, Compiled, Issues) ||
		!Compiler::PublishSet(Compiled, TEXT("/Game/DskRealmProbe"), false, Published, Issues))
	{
		return Fail(Issues.IsEmpty() ? TEXT("Starfall compilation failed.") : Issues[0].Diagnostic.Message);
	}
	Set.Reset(Published);
	if (!Set || !Set->FindSkill(TEXT("Ultimate")) || !Set->Stages.Contains(TEXT("Ultimate.Cast"))) { return Fail(TEXT("Starfall stage not published.")); }
	bPerformance = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillPerformance"));
	bControl = bPerformance && FParse::Param(FCommandLine::Get(), TEXT("DreamSkillNoFilters"));
	if (bControl)
	{
		auto& Actions = Set->Skills.FindChecked(TEXT("Ultimate"))->Definition.Actions;
		for (auto& Action : Actions)
		{
			Action.Effects.RemoveAll([](const auto& E) { return E.Kind == EDreamSkillEffectKind::Screen; });
		}
	}
	Arena = Scenery.Build(World, false);
	const FVector Position = Ground + FVector(280, 525, 220);
	Base = World.SpawnActor<ACameraActor>(Position, (Ground + FVector(0, 0, 99) - Position).Rotation());
	if (!Base.IsValid() || !Arena.IsValid()) { return Fail(TEXT("Battlefield failed.")); }
	Base->GetCameraComponent()->SetFieldOfView(56);
	Base->GetCameraComponent()->SetConstraintAspectRatio(false);
	auto& Battle = Base->GetCameraComponent()->PostProcessSettings;
	Battle.bOverride_AutoExposureMethod = true;
	Battle.AutoExposureMethod = AEM_Manual;
	Battle.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Battle.AutoExposureApplyPhysicalCameraExposure = false;
	Battle.bOverride_AutoExposureBias = true;
	Battle.AutoExposureBias = -.4f;
	Base->GetCameraComponent()->SetPostProcessBlendWeight(1.f);
	Viewer->SetViewTarget(Base.Get());
	Capture = UGameViewportClient::OnScreenshotCaptured().AddSP(AsShared(), &FDskRealmProbe::Captured);
	Log(FString::Printf(TEXT("ASSETS load_ms=%.3f set=%s stage=Starfall fingerprint=%s"), (FPlatformTime::Seconds()-Load)*1000,
		*Set->SetId.ToString(), *Set->Fingerprint));
	return true;
}

bool FDskRealmProbe::Setup(UWorld& World)
{
	using namespace UE::DreamSkill::Tests::RealmProbe;
	Handle = {};
	Costs = Twin = {};
	Time = Point = Wait = Checks = Hits = Marks = PeerChecks = 0;
	PeakBytes = 0;
	ReadyMs = 0;
	bCaptured = bWaiting = bAccepted = bSkipped = bPeerAccepted = false;
	Proxy.Reset();
	PeerProxy.Reset();
	if (Run == ERun::Dual)
	{
		ExtraPlayer = Instance->CreateLocalPlayer(1, Error, true);
		if (!ExtraPlayer.IsValid()) { return Fail(TEXT("Cannot create second viewer.")); }
		Peer = ExtraPlayer->GetPlayerController(&World);
		if (!Peer.IsValid() || !Peer->GetHUD() || !Peer->GetPawn()) { return Fail(TEXT("Missing second player or HUD.")); }
		Peer->SetViewTarget(Base.Get());
		World.GetGameViewport()->LayoutPlayers();
	}
	Hero = World.SpawnActor<ADskGasFighter>();
	Enemy = World.SpawnActor<ADskGasFighter>();
	if (!Hero.IsValid() || !Enemy.IsValid()) { return Fail(TEXT("GAS actors failed.")); }
	if (!Scenery.Dress(*Hero.Get(), Error)) { return false; }
	auto* Capsule = NewObject<UCapsuleComponent>(Enemy.Get());
	Enemy->SetRootComponent(Capsule);
	Capsule->InitCapsuleSize(25.f, 65.f);
	Capsule->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Capsule->SetCollisionObjectType(ECC_Pawn);
	Capsule->SetCollisionResponseToAllChannels(ECR_Overlap);
	Capsule->SetGenerateOverlapEvents(false);
	Capsule->SetWorldLocation(Ground + FVector(1350,0,50));
	Capsule->RegisterComponent();
	Vitals = NewObject<UDskStarfallVitals>(Enemy.Get());
	Enemy->ASC->AddAttributeSetSubobject(Vitals.Get());
	Enemy->ASC->InitAbilityActorInfo(Enemy.Get(), Enemy.Get());
	Hero->ASC->AddAttributeSetSubobject(Hero->Attributes.Get());
	Hero->ASC->InitAbilityActorInfo(Hero.Get(), Hero.Get());
	Backend = NewObject<UDreamSkillGASBackend>(Hero.Get());
	Backend->Costs.Attributes.Add(TEXT("Energy"), UDskGasAttributes::GetEnergyAttribute());
	Host = NewObject<UDreamSkillComponent>(Hero.Get());
	Host->bAutoAdvance = false;
	Host->RegisterComponent();
	auto& Skill = Set->Skills.FindChecked(TEXT("Ultimate"))->Definition;
	auto* CastAction = Skill.Actions.FindByPredicate([](const auto& Action) { return Action.Id == TEXT("Cast"); });
	if (!CastAction || !CastAction->Space.bEnabled) { return Fail(TEXT("Starfall lacks the authored space contract.")); }
	// Equip and Bind each pin a copy. Only the transient publication changes during this setup call.
	TGuardValue<EDreamSkillSpaceMode> RestoreMode(CastAction->Space.Mode,
		Run == ERun::Isolated ? EDreamSkillSpaceMode::Isolated : CastAction->Space.Mode);
	if (!Host->Equip(Set.Get(), Backend.Get(), Error)) { return false; }
	auto* Combat = NewObject<UDreamSkillCombatComponent>(Hero.Get());
	Combat->RegisterComponent();
	Combat->CanTarget = [Victim = Enemy](FName Filter, AActor& Actor) { return Filter == TEXT("Enemy") && &Actor == Victim.Get(); };
	Combat->TargetId = [Victim = Enemy](AActor& Actor) -> uint64 { return &Actor == Victim.Get() ? 1 : 0; };
	const TWeakPtr<FDskRealmProbe> Weak = AsShared();
	Combat->ApplyEffect = [Weak](const FDreamSkillImpact& Impact)
	{
		const auto Self = Weak.Pin();
		return Self && Self->Hit(Impact);
	};
	if (!Combat->Bind(Host.Get())) { return Fail(TEXT("Cannot bind combat.")); }
	Host->OnMarker.AddSPLambda(this, [this](FDreamSkillActionHandle Current, FName Marker, int32 At)
	{
		if (Handle != Current) { Fail(TEXT("Stale marker generation.")); }
		++Marks;
		Log(FString::Printf(TEXT("MARK run=%s at=%d name=%s"), Name(), At, *Marker.ToString()));
	});
	Show = NewObject<UDreamSkillPresentationComponent>(Hero.Get());
	Show->bAutoTail = false;
	Show->RegisterComponent();
	Show->Actors.Add(TEXT("Hero"), Hero.Get());
	HeroMaterial = Scenery.Body->GetMaterial(0);
	if (bPerformance && !UE::DreamSkill::Tests::Starfall::BindEffects(*Show.Get(), Error)) { return false; }
	if (bFilm && bPerformance && !UE::DreamSkill::Tests::Starfall::WriteScore(*Show.Get(), *CastAction, Folder / TEXT("Starfall.wav")))
	{
		return Fail(TEXT("Could not render Starfall's action-clock score."));
	}
	using EPolicy = EDreamSkillViewPolicy;
	const EPolicy Policy = Run == ERun::Off ? EPolicy::Off : Run == ERun::Short ? EPolicy::Short :
		Run == ERun::Budget ? EPolicy::LowBudget : EPolicy::Full;
	if (!Show->Bind(Host.Get(), Set.Get()) || !Show->SetViewer(Viewer.Get(), Policy)) { return Fail(TEXT("Cannot bind explicit viewer.")); }
	if (Run == ERun::Dual && !Show->SetViewer(Peer.Get(), EPolicy::Full)) { return Fail(TEXT("Cannot bind second viewer.")); }
	const int32 ViewCount = Run == ERun::Dual ? 2 : WantsRealm() ? 1 : 0;
	for (int32 I = 0; I < ViewCount; ++I)
	{
		const bool bSecond = I == 1;
		FDreamSkillSpaceBinding Binding;
		Binding.Mesh = Scenery.Body;
		Binding.Weapon = Scenery.Weapon;
		Binding.SourceToRealm = FTransform(-Ground);
		Binding.Grade = [](int32 Ms, FMinimalViewInfo& Camera)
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
			PP.MotionBlurAmount = 0;
		};
		if (Run == ERun::Isolated)
		{
			// A real local pose override distinguishes Isolated from the matched Hybrid entry.
			Binding.Pose = [](int32, TArray<FTransform>& Bones)
			{
				if (Bones.IsEmpty()) { return false; }
				Bones[0].AddToTranslation(FVector(15,0,12));
				return true;
			};
		}
		Binding.BuildScene = [Weak, bSecond](UWorld& Secondary, AActor& Actor)
		{
			const auto Self = Weak.Pin();
			if (!Self || !Self->Hero.IsValid() || Secondary.GetGameInstance() || Secondary.GetFirstPlayerController() || Secondary.GetNetDriver()
				|| Actor.GetWorld() != &Secondary || &Secondary == Self->Hero->GetWorld()) { return false; }
			(bSecond ? Self->PeerProxy : Self->Proxy) = &Actor;
			return Self->Scenery.Build(Secondary, true) != nullptr;
		};
		Binding.AcceptFrame = [Weak, bSecond](UTextureRenderTarget2D& Texture, AActor& Actor)
		{
			const auto Self = Weak.Pin();
			return Self && Self->Accept(Texture, Actor, bSecond);
		};
		if (!Show->BindSpace(bSecond ? Peer.Get() : Viewer.Get(), TEXT("StarOcean"), Binding)) { return Fail(TEXT("Space binding rejected.")); }
	}
	Started = FPlatformTime::Seconds();
	if (Run == ERun::Reenter)
	{
		// Cancel before deferred publication. The next request owns a different ticket.
		if (!Show->PrewarmSpace(Viewer.Get(), TEXT("Ultimate"), TEXT("Cast"))) { return Fail(TEXT("Initial prewarm was rejected.")); }
		Show->CancelPrewarm(Viewer.Get());
		Show->CancelPrewarm(Viewer.Get());
		if (Show->SpaceOutput(Viewer.Get())) { return Fail(TEXT("Cancelled prewarm remained addressable.")); }
		Log(TEXT("REENTER invalidated first request before deferred completion"));
	}
	if (WantsRealm() && !Show->PrewarmSpace(Viewer.Get(), TEXT("Ultimate"), TEXT("Cast"))) { return Fail(TEXT("Prewarm submission rejected.")); }
	if (Run == ERun::Dual && !Show->PrewarmSpace(Peer.Get(), TEXT("Ultimate"), TEXT("Cast"))) { return Fail(TEXT("Second prewarm rejected.")); }
	return true;
}

bool FDskRealmProbe::Hit(const FDreamSkillImpact& Impact)
{
	if (!Hero.IsValid() || !Enemy.IsValid() || !Vitals.IsValid() || Hits || Impact.Target.Get() != Enemy.Get() || Impact.Source.Get() != Hero.Get()
		|| Impact.Handle != Handle || Impact.Hit != TEXT("Pulse") || Impact.Effect != TEXT("GE_StarfallDamage") || Impact.AtMs != 2800.
		|| Impact.Power != 40.f || Enemy->GetWorld() != Viewer->GetWorld()) { return Fail(TEXT("Unexpected hit, world or generation.")); }
	auto* Effect = NewObject<UGameplayEffect>(GetTransientPackage(), NAME_None, RF_Transient);
	Effect->DurationPolicy = EGameplayEffectDurationType::Instant;
	auto& Op = Effect->Modifiers.AddDefaulted_GetRef();
	Op.Attribute = UDskStarfallVitals::GetHealthAttribute();
	Op.ModifierOp = EGameplayModOp::Additive;
	Op.ModifierMagnitude = FScalableFloat(-Impact.Power);
	const auto Applied = Enemy->ASC->ApplyGameplayEffectToSelf(Effect, 1.f, Hero->ASC->MakeEffectContext());
	if (!Applied.WasSuccessfullyApplied() || Vitals->GetHealth() != 60.f) { return Fail(TEXT("Pulse was not committed by the host ASC.")); }
	++Hits;
	Log(FString::Printf(TEXT("HIT run=%s at=2800 count=%d health=%.0f host=%s"), Name(), Hits, Vitals->GetHealth(), *Hero->GetWorld()->GetName()));
	return true;
}

bool FDskRealmProbe::Accept(UTextureRenderTarget2D& Texture, AActor& Actor, bool bSecond)
{
	using namespace UE::DreamSkill::Tests::RealmProbe;
	if (Phase == EPhase::Done || &Actor != (bSecond ? PeerProxy.Get() : Proxy.Get()) || !Viewer.IsValid() || Actor.GetWorld() == Viewer->GetWorld()) { return false; }
	const int32 Attempt = ++(bSecond ? PeerChecks : Checks);
	bool& Accepted = bSecond ? bPeerAccepted : bAccepted;
	auto* Body = Cast<UPoseableMeshComponent>(Actor.GetRootComponent());
	auto* Weapon = Actor.FindComponentByClass<UStaticMeshComponent>();
	const bool bReplica = Body && Weapon && Body->GetSkinnedAsset() == Scenery.Manny.Get()
		&& Weapon->GetAttachParent() == Body && Weapon->GetAttachSocketName() == TEXT("hand_r")
		&& Weapon->GetStaticMesh() == Scenery.Cone.Get() && Body->IsRegistered() && Weapon->IsRegistered();
	if (!bReplica) { Fail(TEXT("Realm body or hand_r weapon binding missing.")); return false; }
#if UE_WITH_PSO_PRECACHING
	if (Body->IsPSOPrecaching() || Weapon->IsPSOPrecaching()) { return false; }
#endif
	const FIntPoint Size(Texture.SizeX, Texture.SizeY);
	TArray<FColor> Pixels;
	auto* Resource = Texture.GameThread_GetRenderTargetResource();
	if (!Resource || !Resource->ReadPixels(Pixels) || Pixels.Num() != Size.X * Size.Y) { return false; }
	const FImageCheck Check(Pixels);
	const bool bAccept = Check.Ready() && Run != ERun::Reject;
	if (bAccept || Attempt <= 2 || Attempt % 30 == 0)
	{
		Log(FString::Printf(TEXT("CANDIDATE run=%s viewer=%d attempt=%d size=%dx%d armor=%d blade=%d blue=%d lit=%d luma=%.2f valid=%d accepted=%d checked_ms=%.3f"),
			Name(), bSecond ? 2 : 1, Attempt, Size.X, Size.Y, Check.Body, Check.Blade, Check.Blue, Check.Lit, Check.Mean, int32(Check.Ready()),
			int32(bAccept), (FPlatformTime::Seconds()-Started)*1000));
	}
	if (Attempt == 1 || (bAccept && !Accepted))
	{
		const auto Path = Folder / FString::Printf(TEXT("%s-candidate%s-%d.png"), Name(), bSecond ? TEXT("-P2") : TEXT(""), Attempt);
		if (!WritePNG(Path, Size, MoveTemp(Pixels))) { Fail(TEXT("Candidate PNG write failed.")); return false; }
	}
	Accepted |= bAccept;
	return bAccept;
}

bool FDskRealmProbe::BeginCast()
{
	const auto Status = Show->SpaceStatus(Viewer.Get());
	ReadyMs = (FPlatformTime::Seconds() - Started) * 1000.;
	Log(FString::Printf(TEXT("PREWARM run=%s wall_ms=%.2f ready_ms=%.2f checks=%d rejected=%d ready=%d fallback=%d reason=%s"),
		Name(), ReadyMs, Status.ReadyMs, Checks, Status.Rejected, int32(Status.bReady), int32(Status.bFallback), *Status.Reason));
	if (WantsRealm() && Run != ERun::Reject && (!bAccepted || !Status.bReady)) { return Fail(TEXT("No validated first frame.")); }
	if (Run == ERun::Dual && (!bPeerAccepted || !Show->SpaceStatus(Peer.Get()).bReady)) { return Fail(TEXT("Second candidate unconfirmed.")); }
	if (Run == ERun::Reject && (bAccepted || Status.bReady)) { return Fail(TEXT("Rejected frame was published.")); }
	if (!WantsRealm() && (Realms->GetStats().Active || Views->NumViews() || Checks)) { return Fail(TEXT("Short/Off allocated a scene.")); }
	const auto Reply = Host->Request(TEXT("Ultimate"));
	if (Reply.Result != EDreamSkillResult::CommittedRunning) { return Fail(TEXT("Request failed: ") + Reply.Reason.ToString()); }
	Handle = Host->Current();
	const float Cooldown = Backend->Costs.Remaining(*Hero->ASC, Set->FindSkill(TEXT("Ultimate"))->SkillId);
	if (!Handle.ExecutionId.IsValid() || Hero->Attributes->GetEnergy() != 0 || !FMath::IsNearlyEqual(Cooldown, 18.f, .01f))
	{
		return Fail(TEXT("GAS payment or cooldown failed."));
	}
	Log(FString::Printf(TEXT("CAST run=%s id=%s generation=%u energy=%.0f cooldown=%.3f"),
		Name(), *Handle.ExecutionId.ToString(), Handle.Generation, Hero->Attributes->GetEnergy(), Cooldown));
	Phase = EPhase::Settle;
	Wait = 0;
	return true;
}

bool FDskRealmProbe::EntryCheck()
{
	using namespace UE::DreamSkill::Tests::RealmProbe;
	auto* Target = Show->SpaceOutput(Viewer.Get());
	if (!Proxy.IsValid() || !IsValid(Target)) { return Fail(TEXT("No displayed texture or proxy.")); }
	auto* Replica = Cast<UPoseableMeshComponent>(Proxy->GetRootComponent());
	auto* Blade = Proxy->FindComponentByClass<UStaticMeshComponent>();
	if (!Replica || !Blade) { return Fail(TEXT("Lost handoff geometry.")); }
	USceneCaptureComponent2D* Active = nullptr;
	for (TObjectIterator<USceneCaptureComponent2D> It; It; ++It)
	{
		if (It->GetWorld() == Proxy->GetWorld() && It->TextureTarget == Target && It->IsRegistered()) { Active = *It; break; }
	}
	if (!Active) { return Fail(TEXT("No capture writing the shown realm texture.")); }
	const auto& HostPOV = Viewer->PlayerCameraManager->GetCameraCacheView();
	const double Pos = FVector::Distance(HostPOV.Location - Ground, Active->GetComponentLocation());
	const double Angle = FMath::RadiansToDegrees(HostPOV.Rotation.Quaternion().AngularDistance(Active->GetComponentQuat()));
	const double Lens = FMath::Abs(HostPOV.FOV - Active->FOVAngle);
	const double Weapon = FVector::Distance(Scenery.Weapon->GetComponentLocation() - Ground, Blade->GetComponentLocation());
	const auto& Source = Scenery.Body->GetComponentSpaceTransforms();
	const auto& Bones = Replica->GetComponentSpaceTransforms();
	if (Bones.IsEmpty() || Bones.Num() != Source.Num()) { return Fail(TEXT("Bone counts differ on entry.")); }
	double Bone = 0;
	for (int32 I = 0; I < Source.Num(); ++I)
	{
		const auto From = Scenery.Body->GetComponentTransform().TransformPosition(Source[I].GetLocation()) - Ground;
		const auto To = Replica->GetComponentTransform().TransformPosition(Bones[I].GetLocation());
		Bone = FMath::Max(Bone, FVector::Distance(From, To));
	}
	Log(FString::Printf(TEXT("ENTRY run=%s pos_cm=%.4f angle_deg=%.4f fov_deg=%.4f bone_cm=%.4f weapon_cm=%.4f host=%s realm=%s"),
		Name(), Pos, Angle, Lens, Bone, Weapon, *Viewer->GetWorld()->GetName(), *Proxy->GetWorld()->GetName()));
	const double Offset = Run == ERun::Isolated ? FVector(15,0,12).Size() : 0.;
	return (Pos < .5 && Angle < .2 && Lens < .2 && FMath::Abs(Bone - Offset) < .5 && FMath::Abs(Weapon - Offset) < .5)
		|| Fail(TEXT("Entry pose or mapped camera mismatch."));
}

bool FDskRealmProbe::Step()
{
	using namespace UE::DreamSkill::Tests::RealmProbe;
	const bool bJump = Run == ERun::Jump && Time == 349;
	if (bJump) { while (Points[Point] < 2750) { ++Point; } }
	const int32 SampleMs = bFilm ? (Time / 10 + 1) * 10 : Time + 16;
	const int32 Next = bJump ? 2750 : FMath::Min(SampleMs, Points[Point]);
	Scenery.Pose(Next);
	if (Next == 2775 && !Enemy->SetActorLocation(Ground + FVector(600,0,50))) { return Fail(TEXT("Target could not enter the arena.")); }
	if (!Host->AdvanceTo(Handle, Next)) { return Fail(FString::Printf(TEXT("Host refused %d ms."), Next)); }
	Time = Next;
	if (Run == ERun::Lost && Time == 1200)
	{
		if (!Proxy.IsValid() || !Proxy->Destroy()) { return Fail(TEXT("Proxy not available for loss test.")); }
		Show->PumpSpaces();
	}
	if (Run == ERun::Skip && Time == 1200)
	{
		bSkipped = Show->SkipViewer(Handle, Viewer.Get());
		if (!bSkipped || !Host->IsActiveSkill() || !Backend->IsLive(Handle)) { return Fail(TEXT("Viewer skip cancelled the host or failed.")); }
	}
	if (Run == ERun::Dual && Time == 1200)
	{
		if (bPerformance && FParse::Param(FCommandLine::Get(), TEXT("DeterministicAudio")))
		{
			const auto Before = Show->EffectStatus(Peer.Get());
			FDreamSkillMix Mute;
			Mute.bMuted = true;
			if (!Show->SetMix(Peer.Get(), Mute)) { return Fail(TEXT("Mix update failed")); }
			const auto After = Show->EffectStatus(Peer.Get());
			const auto First = Show->EffectStatus(Viewer.Get());
			Log(FString::Printf(TEXT("MIX before=%d muted=%d other=%d kept_screen=%d"), Before.Voices, After.Voices, First.Voices, After.Screen));
			if (Before.Voices != 2 || After.Voices || First.Voices != 2 || After.Screen != 1 || !After.bMuted)
			{
				return Fail(TEXT("Per-viewer mute crossed the player boundary"));
			}
		}
		if (!Show->SkipViewer(Handle, Peer.Get()) || !Show->IsViewing(Viewer.Get()) || !Host->IsActiveSkill())
		{
			return Fail(TEXT("Second viewer could not skip independently."));
		}
	}
	if (Time == Points[Point] || bFilm) { Phase = EPhase::Settle; Wait = 0; }
	return true;
}

bool FDskRealmProbe::CompareCut()
{
	using namespace UE::DreamSkill::Tests::RealmProbe;
	const bool bIn = ExpectedInside();
	FScreenPose Now;
	if (bIn && !Proxy.IsValid()) { return Fail(TEXT("No proxy at boundary.")); }
	auto* Blade = bIn ? Proxy->FindComponentByClass<UStaticMeshComponent>() : Scenery.Weapon.Get();
	USkinnedMeshComponent* Mesh = bIn ? static_cast<USkinnedMeshComponent*>(Cast<UPoseableMeshComponent>(Proxy->GetRootComponent()))
		: static_cast<USkinnedMeshComponent*>(Scenery.Body.Get());
	if (!Blade || !Mesh) { return Fail(TEXT("Boundary pose unavailable.")); }
	const FVector Shift = bIn ? FVector::ZeroVector : -Ground;
	Now.Blade = Blade->GetComponentTransform();
	Now.Blade.AddToTranslation(Shift);
	for (const auto& Bone : Mesh->GetComponentSpaceTransforms())
	{
		auto& Transform = Now.Bones.Add_GetRef(Bone * Mesh->GetComponentTransform());
		Transform.AddToTranslation(Shift);
	}
	if (bIn)
	{
		auto* Output = Show->SpaceOutput(Viewer.Get());
		for (TObjectIterator<USceneCaptureComponent2D> It; It; ++It)
		{
			if (It->GetWorld() != Proxy->GetWorld() || It->TextureTarget != Output || !It->IsRegistered()) { continue; }
			Now.Camera = It->GetComponentTransform();
			Now.FOV = It->FOVAngle;
			break;
		}
	}
	else
	{
		const auto& POV = Viewer->PlayerCameraManager->GetCameraCacheView();
		Now.Camera = FTransform(POV.Rotation, POV.Location + Shift);
		Now.FOV = POV.FOV;
	}
	if (Now.FOV <= 0 || Now.Bones.IsEmpty()) { return Fail(TEXT("No rendered camera at cut.")); }
	if (Time == 349 || Time == 2749) { Previous = MoveTemp(Now); return true; }
	if (Now.Bones.Num() != Previous.Bones.Num()) { return Fail(TEXT("Cut pose size mismatch.")); }
	auto Angle = [](const FTransform& A, const FTransform& B)
	{
		return FMath::RadiansToDegrees(A.GetRotation().AngularDistance(B.GetRotation()));
	};
	double Bones = 0., Rotation = 0.;
	for (int32 I = 0; I < Now.Bones.Num(); ++I)
	{
		Bones = FMath::Max(Bones, FVector::Distance(Now.Bones[I].GetLocation(), Previous.Bones[I].GetLocation()));
		Rotation = FMath::Max(Rotation, Angle(Now.Bones[I], Previous.Bones[I]));
	}
	Log(FString::Printf(TEXT("CUT run=%s from_ms=%d to_ms=%d pos_cm=%.4f angle_deg=%.4f fov_deg=%.4f bone_cm=%.4f bone_deg=%.4f weapon_cm=%.4f weapon_deg=%.4f"),
		Name(), Time-1, Time, FVector::Distance(Now.Camera.GetLocation(), Previous.Camera.GetLocation()), Angle(Now.Camera, Previous.Camera),
		FMath::Abs(Now.FOV - Previous.FOV), Bones, Rotation, FVector::Distance(Now.Blade.GetLocation(), Previous.Blade.GetLocation()), Angle(Now.Blade, Previous.Blade)));
	if (FVector::Distance(Now.Camera.GetLocation(), Previous.Camera.GetLocation()) > 1. ||
		Angle(Now.Camera, Previous.Camera) > .5 || FMath::Abs(Now.FOV - Previous.FOV) > .1 ||
		Bones > 2. || Rotation > 2. || FVector::Distance(Now.Blade.GetLocation(), Previous.Blade.GetLocation()) > 2.
		|| Angle(Now.Blade, Previous.Blade) > 2.) { return Fail(TEXT("Adjacent samples diverged at the handoff.")); }
	return true;
}

bool FDskRealmProbe::CheckEffects()
{
	const auto S = Show->EffectStatus(Viewer.Get());
	const bool bInside = ExpectedInside();
	float Outline = 0, Dissolve = 0;
	if (bInside && Proxy.IsValid())
	{
		const auto* Mesh = Cast<UPoseableMeshComponent>(Proxy->GetRootComponent());
		if (auto* MID = Mesh ? Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0)) : nullptr)
		{
			if (MID == HeroMaterial.Get()) { return Fail(TEXT("Proxy reuses a live actor MID.")); }
			MID->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Outline")), Outline);
			MID->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Dissolve")), Dissolve);
		}
	}
	Log(FString::Printf(TEXT("FX run=%s ms=%d realm=%d systems=%d lights=%d slots=%d environment=%d screen=%d voices=%d outline=%.3f dissolve=%.3f control=%d"),
		Name(), Time, int32(bInside), S.Particles, S.Lights, S.MaterialSlots, S.Environment, S.Screen, S.Voices, Outline, Dissolve, int32(bControl)));
	if (!HeroMaterial.IsValid() || Scenery.Body->GetMaterial(0) != HeroMaterial.Get()) { return Fail(TEXT("Host material was replaced.")); }
	if (S.Environment != int32(bInside && Time > 420 && Time < 2690)) { return Fail(TEXT("Environment tint outside its envelope")); }
	if (FParse::Param(FCommandLine::Get(), TEXT("DeterministicAudio")) && (Time == 1200 || Time == 2800) &&
		S.Voices != (Show->IsViewing(Viewer.Get()) ? 2 : 0)) { return Fail(TEXT("Unexpected action-clock voice count")); }
	if (Time == 1200 && bInside)
	{
		const bool bLow = Run == ERun::Budget;
		if (S.Particles != (bLow ? 1 : 2) || S.Lights != (bLow ? 1 : 2) || !S.MaterialSlots || Outline < 3.7f ||
			(bLow ? Dissolve != 0.f : Dissolve < .2f) || S.Screen != int32(!bControl)) { return Fail(TEXT("Charge effect mismatch")); }
		if (Run == ERun::Dual && Show->EffectStatus(Peer.Get()).Num()) { return Fail(TEXT("Skipped peer retained resources")); }
	}
	if (Time == 2600 && bInside && S.Screen != (bControl ? 0 : (Run == ERun::Budget ? 1 : 2))) { return Fail(TEXT("Release filters")); }
	if (Time == 2750 && (S.MaterialSlots || S.Lights || S.Particles || S.Screen)) { return Fail(TEXT("Carry-over at Return")); }
	if (Time == 2800 && Show->IsViewing(Viewer.Get()))
	{
		const int32 Shared = Run == ERun::Dual ? 0 : 1;
		if (S.Lights != Shared || S.Particles != Shared || S.Screen != (bControl ? 0 : (Run == ERun::Budget ? 1 : 2)))
		{
			return Fail(TEXT("Battlefield impact resources"));
		}
	}
	if (!Show->IsViewing(Viewer.Get()) && S.Num()) { return Fail(TEXT("Orphan viewer")); }
	if (Time >= 3400 && (Hero->FindComponentByClass<ULightComponent>() || Hero->FindComponentByClass<UNiagaraComponent>()))
	{
		return Fail(TEXT("Battlefield resources survived recovery"));
	}
	return true;
}

bool FDskRealmProbe::Inspect()
{
	using namespace UE::DreamSkill::Tests::RealmProbe;
	const auto Status = Show->SpaceStatus(Viewer.Get());
	const auto& POV = Viewer->PlayerCameraManager->GetCameraCacheView();
	Log(FString::Printf(TEXT("POINT run=%s ms=%d ready=%d shown=%d fallback=%d released=%d hostDirector=%d realmDirector=%d owned=%d ")
		TEXT("serial=%llu captures=%d rt=%dx%d bytes=%lld host_fov=%.3f hits=%d hud=%d move=%d look=%d reason=%s"),
		Name(), Time, int32(Status.bReady), int32(Status.bShown), int32(Status.bFallback), int32(Status.bReleased),
		int32(Status.bHostDirector), int32(Status.bRealmDirector), int32(Status.bTaken), Status.Serial, Status.Captures,
		Status.Size.X, Status.Size.Y, Views->GetTargetBytes(), POV.FOV, Hits, int32(Viewer->GetHUD()->bShowHUD),
		int32(Viewer->IsMoveInputIgnored()), int32(Viewer->IsLookInputIgnored()), *Status.Reason));
	if (Viewer->GetPawn() != Pawn.Get() || Viewer->GetWorld() != Hero->GetWorld() || Viewer->GetWorld()->GetGameInstance() != Instance.Get()
		|| Host->Current() != Handle || !Backend->IsLive(Handle) || !Hero->HasAuthority() || !Hero->GetActorLocation().Equals(Ground, .01)
		|| Hero->Attributes->GetEnergy() != 0.f || Hits != int32(Time >= 2800) || Vitals->GetHealth() != (Time >= 2800 ? 60.f : 100.f))
	{
		return Fail(TEXT("Gameplay identity, position, energy or hit invariant failed."));
	}
	if (bPerformance && !CheckEffects()) { return false; }
	if (Status.bShown != ExpectedInside()) { return Fail(TEXT("Incorrect visible world for this marker.")); }
	if (Run == ERun::Cold && (Time == 349 || Time == 350 || Time == 2749 || Time == 2750) && !CompareCut()) { return false; }
	if (Run == ERun::Dual)
	{
		if (!Peer.IsValid() || !Peer->GetHUD() || Peer->GetWorld() != Viewer->GetWorld() || Peer->GetLocalPlayer() == Viewer->GetLocalPlayer())
		{
			return Fail(TEXT("Second local viewer lost."));
		}
		const auto Second = Show->SpaceStatus(Peer.Get());
		Log(FString::Printf(TEXT("PEER ms=%d shown=%d released=%d shows=%d hides=%d bytes=%lld views=%d total_bytes=%lld"),
			Time, int32(Second.bShown), int32(Second.bReleased), Second.Shows, Second.Hides, Second.Bytes, Views->NumViews(), Views->GetTargetBytes()));
		if (Time >= 350 && Time < 1200)
		{
			Log(FString::Printf(TEXT("DUAL viewer=%s camera=%s peer=%s camera=%s ignore=%d/%d hud=%d/%d taken=%d proxy=%d/%d separate=%d outputs=%d/%d different=%d"),
				*GetNameSafe(Viewer.Get()), *GetNameSafe(Viewer->GetViewTarget()), *GetNameSafe(Peer.Get()), *GetNameSafe(Peer->GetViewTarget()),
				int32(Viewer->IsLookInputIgnored()), int32(Peer->IsLookInputIgnored()), int32(Viewer->GetHUD()->bShowHUD), int32(Peer->GetHUD()->bShowHUD),
				int32(Second.bTaken), int32(Proxy.IsValid()), int32(PeerProxy.IsValid()),
				int32(Proxy.IsValid() && PeerProxy.IsValid() && Proxy->GetWorld() != PeerProxy->GetWorld()),
				int32(Show->SpaceOutput(Viewer.Get()) != nullptr), int32(Show->SpaceOutput(Peer.Get()) != nullptr),
				int32(Show->SpaceOutput(Viewer.Get()) != Show->SpaceOutput(Peer.Get()))));
			if (!Second.bShown || !Second.bTaken || !PeerProxy.IsValid() || !Proxy.IsValid() || Proxy->GetWorld() == PeerProxy->GetWorld()
				|| !Show->SpaceOutput(Peer.Get()) || Show->SpaceOutput(Peer.Get()) == Show->SpaceOutput(Viewer.Get())
				|| Peer->GetViewTarget() == Viewer->GetViewTarget() || !Peer->IsLookInputIgnored() || Peer->GetHUD()->bShowHUD)
			{
				return Fail(TEXT("Independent player scenes or camera ownership missing."));
			}
		}
		if (Time >= 1200 && (Second.bShown || !Second.bReleased || Second.Shows != 1 || Second.Hides != 1
			|| Peer->GetViewTarget() != Base.Get() || !Peer->GetHUD()->bShowHUD || Peer->IsLookInputIgnored() || Peer->IsMoveInputIgnored()))
		{
			return Fail(TEXT("Second viewer did not restore after skip."));
		}
	}
	if (ExpectedInside())
	{
		const auto Size = Run == ERun::Budget ? FIntPoint(480,270) : FIntPoint(960,540);
		const int32 Num = Run == ERun::Dual && Time < 1200 ? 2 : 1;
		if (!bAccepted || !Status.bTaken || !Status.bHostDirector || !Status.bRealmDirector || Status.Size != Size
			|| Views->NumViews() != Num || Realms->GetStats().Active != Num || Views->GetTargetBytes() != int64(Size.X)*Size.Y*4*Num)
		{
			return Fail(TEXT("Realm ownership, directors or RT budget mismatch."));
		}
		if (Time == 350 && !EntryCheck()) { return false; }
	}
	if (Time == 2750 && (Run <= ERun::Budget || Run == ERun::Isolated || Run == ERun::Dual))
	{
		Log(FString::Printf(TEXT("RETURN run=%s matched=%d pos_cm=%.4f angle_deg=%.4f fov_deg=%.4f bone_cm=%.4f weapon_cm=%.4f"),
			Name(), int32(Status.bMatched), Status.ReturnErrorCm, Status.ReturnAngleDeg, Status.ReturnFovError,
			Status.BoneErrorCm, Status.WeaponErrorCm));
		if (!Status.bMatched || Status.ReturnErrorCm > .5 || Status.ReturnAngleDeg > .2 || Status.ReturnFovError > .2
			|| Status.BoneErrorCm > .5 || Status.WeaponErrorCm > .5) { return Fail(TEXT("Return pose or mapped camera mismatch.")); }
	}
	if (Run == ERun::Reject && Time >= 350 && (Status.Shows || !Status.bFallback)) { return Fail(TEXT("Missed cut did not stay local.")); }
	if (Run == ERun::Lost && Time >= 1200 && (Status.Shows != 1 || !Status.bFallback || !Status.bReleased ||
		Status.bShown || Views->NumViews() || Actors->NumActors() || Realms->GetStats().Active))
	{
		return Fail(TEXT("Lost proxy must release both handles and fall back to the host."));
	}
	if (Run == ERun::Jump && Time >= 2750 && (Status.Shows || !Status.bFallback)) { return Fail(TEXT("Skipped interval was presented late.")); }
	if ((!WantsRealm() || Time >= 2750 || bSkipped || (Run == ERun::Reject && Time >= 350)) &&
		(Views->NumViews() || Views->GetTargetBytes() || Actors->NumActors() || Realms->GetStats().Active))
	{
		return Fail(TEXT("View resources survived policy release."));
	}
	if (Time >= 3400 || Run == ERun::Off || (Run == ERun::Short && Time >= 350) || bSkipped)
	{
		if (Viewer->GetViewTarget() != Base.Get() || !Viewer->GetHUD()->bShowHUD || Viewer->IsMoveInputIgnored() || Viewer->IsLookInputIgnored())
		{
			return Fail(TEXT("Host camera, input or HUD not restored."));
		}
	}
	return true;
}

void FDskRealmProbe::Captured(int32 W, int32 H, const TArray<FColor>& Pixels)
{
	using namespace UE::DreamSkill::Tests::RealmProbe;
	if (!bWaiting || Phase != EPhase::Settle) { return; }
	bWaiting = false;
	bCaptured = true;
	const auto File = Folder / (bFilm ? FString::Printf(TEXT("Frame-%04d.png"), Time/10) :
		FString::Printf(TEXT("%s-%04d.png"), Name(), Time));
	if (!WritePNG(File, FIntPoint(W,H), Pixels)) { Fail(TEXT("Viewport PNG write failed.")); return; }
	++Shots;
	const FImageCheck Image(Pixels);
	Log(FString::Printf(TEXT("VIEW run=%s ms=%d size=%dx%d armor=%d blade=%d blue=%d lit=%d luma=%.2f realm=%d"),
		Name(), Time, W, H, Image.Body, Image.Blade, Image.Blue, Image.Lit, Image.Mean, int32(ExpectedInside())));
	if (Image.Mean < 3. || Image.Lit < Image.Count / 400 || (ExpectedInside() && !Image.Scene()))
	{
		Fail(TEXT("Blank or missing on-screen realm image."));
	}
	if (Run == ERun::Dual && (Time == 350 || Time == 1200))
	{
		for (int32 I = 0; I < 2; ++I)
		{
			auto* User = Instance->GetLocalPlayerByIndex(I);
			const int32 X = FMath::RoundToInt((User->Origin.X + User->Size.X * .30) * W);
			const int32 Y = FMath::RoundToInt((User->Origin.Y + User->Size.Y * .15) * H);
			const int32 Width = FMath::RoundToInt(User->Size.X * .40 * W), Height = FMath::RoundToInt(User->Size.Y * .70 * H);
			if (Width <= 0 || Height <= 0 || X < 0 || Y < 0 || X + Width > W || Y + Height > H) { Fail(TEXT("Invalid local view rectangle.")); return; }
			TArray<FColor> Interior;
			Interior.Reserve(Width * Height);
			for (int32 Row = Y; Row < Y + Height; ++Row) { Interior.Append(Pixels.GetData() + Row * W + X, Width); }
			const FImageCheck Sample(Interior);
			Log(FString::Printf(TEXT("LOCAL ms=%d viewer=%d blue=%d pixels=%d luma=%.3f"), Time, I + 1, Sample.Blue, Sample.Count, Sample.Mean));
			if (Sample.Scene() != (I == 0 || Time == 350)) { Fail(TEXT("Second player's skip did not isolate the visible output.")); }
		}
	}
}

void FDskRealmProbe::Budget(const FCosts& Sample, const TCHAR* Label)
{
	Log(FString::Printf(TEXT("BUDGET run=%s frames=%d gt_ms=%.3f rt_ms=%.3f gpu_ms=%.3f gpu_samples=%d peak_gt_ms=%.3f ")
		TEXT("rt_peak_bytes=%lld process_peak_bytes=%llu"), Label, Sample.Frames, Sample.GT/FMath::Max(1,Sample.Frames),
		Sample.RT/FMath::Max(1,Sample.Frames), Sample.GpuFrames ? Sample.GPU/Sample.GpuFrames : -1.,
		Sample.GpuFrames, Sample.Peak, PeakBytes, uint64(FPlatformMemory::GetStats().PeakUsedPhysical)));
}

void FDskRealmProbe::Update(UWorld& World)
{
	using namespace UE::DreamSkill::Tests::RealmProbe;
	if (Phase == EPhase::Done) { return; }
	const double Now = FPlatformTime::Seconds();
	if (Now >= Deadline) { Fail(TEXT("Timed out in the standalone render probe.")); }
	if (!Error.IsEmpty()) { Finish(true); return; }
	if (Phase == EPhase::Start)
	{
		if (!World.GetGameViewport() || !World.GetGameViewport()->Viewport || !World.GetFirstPlayerController() || ++Wait < 12) { return; }
		if (!Start(World)) { Finish(true); return; }
		Phase = EPhase::Setup;
		return;
	}
	if (!Viewer.IsValid() || !Pawn.IsValid() || !Viewer->GetHUD() || !Viewer->PlayerCameraManager || !Base.IsValid()
		|| !Instance.IsValid() || !Views.IsValid() || !Realms.IsValid() || !Actors.IsValid())
	{
		Fail(TEXT("Lost viewer or host subsystem."));
		Finish(true);
		return;
	}
	if (Phase == EPhase::Setup)
	{
		if (!Setup(World)) { Finish(true); return; }
		Deadline = FPlatformTime::Seconds() + (bFilm ? 200. : 90.);
		Phase = EPhase::Prepare;
		return;
	}
	if (Phase == EPhase::Released)
	{
		if (++Wait < 4) { return; }
		const auto State = Realms->GetStats();
		Log(FString::Printf(TEXT("CLEAN run=%s active=%d pending=%d idle=%d views=%d actors=%d bytes=%lld released_ms=%.3f"),
			Name(), State.Active, State.Pending, State.Idle, Views->NumViews(), Actors->NumActors(), Views->GetTargetBytes(), (Now-ReleaseAt)*1000.));
		if (State.Active || State.Pending || Views->NumViews() || Actors->NumActors() || Views->GetTargetBytes() || Viewer->GetPawn() != Pawn.Get()
			|| Instance->GetNumLocalPlayers() != 1)
		{
			Fail(TEXT("Resources or gameplay transfer detected after cleanup."));
			Finish(true);
			return;
		}
		if (++Runs == int32(ERun::Count) || bFilm || bControl)
		{
			if (bFilm && Shots != 360) { Fail(TEXT("Incomplete 100 fps capture")); }
			Finish(true);
			return;
		}
		Run = ERun(Runs);
		Phase = EPhase::Setup;
		return;
	}
	if (!Hero.IsValid() || !Host.IsValid() || !Show.IsValid() || !Backend.IsValid() || !Vitals.IsValid() || !Enemy.IsValid())
	{
		Fail(TEXT("Lost gameplay actor during cast."));
		Finish(true);
		return;
	}
	Show->PumpSpaces();
	PeakBytes = FMath::Max(PeakBytes, Views->GetTargetBytes());
	if (Phase == EPhase::Prepare)
	{
		const auto Status = Show->SpaceStatus(Viewer.Get());
		if (++Wait < 4) { return; }
		const auto Second = Run == ERun::Dual ? Show->SpaceStatus(Peer.Get()) : FDreamSkillSpaceStatus{};
		if (!WantsRealm() || (Status.bReady && (Run != ERun::Dual || Second.bReady)) || (Run == ERun::Reject && Checks > 0))
		{
			if (!BeginCast()) { Finish(true); }
		}
		else if (Status.bFallback || Second.bFallback || Checks >= 150 || PeerChecks >= 150)
		{
			Fail(TEXT("Candidate preparation failed: ") + Status.Reason + Second.Reason);
			Finish(true);
		}
		return;
	}
	if (Phase == EPhase::Play)
	{
		// Keep screenshot waits and synchronous GPU readbacks out of the active-window sample.
		if (!bFilm && Time >= 400 && Time < 2700 && Time != 1200 && Time != 2600)
		{
			if (Run == ERun::Dual && Time < 1200) { Twin.Sample(); }
			else { Costs.Sample(); }
		}
		if (!Step()) { Finish(true); }
		return;
	}
	if (bWaiting || ++Wait < 5) { return; }
	if (!bCaptured)
	{
		if (!Inspect()) { Finish(true); return; }
		const bool bFrame = bFilm && Time < 3600 && (Time % 10) == 0;
		if (bFrame || (!bFilm && ((Run == ERun::Cold && Time != 2775 && Time != 3600) || Time == 1200 ||
			(bPerformance && (Run == ERun::Budget || Run == ERun::Dual) && (Time == 2600 || Time == 2800)) ||
			((Run == ERun::Reject || Run == ERun::Isolated || Run == ERun::Dual) && Time == 350) || (Run == ERun::Jump && Time == 2750))))
		{
			if (FScreenshotRequest::IsScreenshotRequested()) { return; }
			bWaiting = true;
			FScreenshotRequest::RequestScreenshot(false, true);
			return;
		}
	}
	bCaptured = false;
	if (bFilm && Time < Points[Point]) { Phase = EPhase::Play; return; }
	const bool bCancel = Run == ERun::Cancel && Time == 1200;
	if (!bCancel && ++Point < UE_ARRAY_COUNT(Points)) { Phase = EPhase::Play; return; }
	if (Run == ERun::Dual) { Budget(Twin, TEXT("Dual")); }
	if (!bFilm) { Budget(Costs, Run == ERun::Dual ? TEXT("DualAfterSkip") : Name()); }
	if (Hits != (bCancel ? 0 : 1) || Marks != (bCancel ? 2 : 6) || !Host->Stop(Handle, bCancel) ||
		Backend->IsLive(Handle) || Host->IsActiveSkill() || Host->AdvanceTo(Handle, 2800))
	{
		Fail(TEXT("Unexpected marker count, impact or host finish."));
		Finish(true);
		return;
	}
	const auto Status = Show->SpaceStatus(Viewer.Get());
	Log(FString::Printf(TEXT("FINISH run=%s cancelled=%d advances=%d shows=%d hides=%d hits=%d markers=%d health=%.0f energy=%.0f"),
		Name(), int32(bCancel), Status.Advances, Status.Shows, Status.Hides, Hits, Marks, Vitals->GetHealth(), Hero->Attributes->GetEnergy()));
	if (bCancel && (Vitals->GetHealth() != 100.f || Viewer->GetViewTarget() != Base.Get() || Viewer->IsMoveInputIgnored()
		|| Viewer->IsLookInputIgnored() || !Viewer->GetHUD()->bShowHUD || Views->NumViews() || Realms->GetStats().Active))
	{
		Fail(TEXT("Active cancellation retained a view, input lock or damage."));
		Finish(true);
		return;
	}
	ReleaseAt = FPlatformTime::Seconds();
	TeardownCast();
	Wait = 0;
	Phase = EPhase::Released;
}

void FDskRealmProbe::TeardownCast()
{
	if (Host.IsValid())
	{
		Host->OnMarker.Clear();
		Host->Unequip();
	}
	if (Hero.IsValid()) { Hero->Destroy(); }
	if (Enemy.IsValid()) { Enemy->Destroy(); }
	if (Instance.IsValid() && ExtraPlayer.IsValid() && Instance->GetLocalPlayers().Contains(ExtraPlayer.Get()))
	{
		Instance->RemoveLocalPlayer(ExtraPlayer.Get());
	}
	ExtraPlayer.Reset();
	Peer.Reset();
}

void FDskRealmProbe::Finish(bool bExit)
{
	if (Phase == EPhase::Done) { return; }
	Phase = EPhase::Done;
	if (Capture.IsValid()) { UGameViewportClient::OnScreenshotCaptured().Remove(Capture); }
	if (!bExit) { return; }
	TeardownCast();
	if (Viewer.IsValid() && OriginalCamera.IsValid() && Viewer->GetViewTarget() == Base.Get()) { Viewer->SetViewTarget(OriginalCamera.Get()); }
	if (Base.IsValid()) { Base->Destroy(); }
	if (Arena.IsValid()) { Arena->Destroy(); }
	if (!Error.IsEmpty()) { Log(FString::Printf(TEXT("FAIL run=%s time=%d reason=%s"), Name(), Time, *Error)); }
	else { Log(FString::Printf(TEXT("PASS runs=%d shots=%d world=host transferred=0"), Runs, Shots)); }
	if (!Folder.IsEmpty() && !FFileHelper::SaveStringToFile(Trace, *(Folder / TEXT("report.txt")),
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
	{
		Fail(TEXT("Could not write report."));
	}
	if (!Error.IsEmpty()) { UE_LOG(LogTemp, Error, TEXT("DSKREALM STOP %s"), *Error); }
	FPlatformMisc::RequestExitWithStatus(false, Error.IsEmpty() ? 0 : 1);
}
#endif

ADskSpaceRenderMode::ADskSpaceRenderMode(const FObjectInitializer& Init) : Super(Init)
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
}

void ADskSpaceRenderMode::BeginPlay()
{
	Super::BeginPlay();
#if DSK_WITH_REALM && DSK_WITH_STAGE
	if (!UE::DreamSkill::Tests::RealmProbe::Enabled() || GetNetMode() != NM_Standalone || !GetWorld()->IsGameWorld()
		|| GetWorld()->GetMapName() != TEXT("Entry")) { return; }
	Probe = MakeShared<FDskRealmProbe>();
	SetActorTickEnabled(true);
#endif
}

void ADskSpaceRenderMode::Tick(float Seconds)
{
	Super::Tick(Seconds);
#if DSK_WITH_REALM && DSK_WITH_STAGE
	if (Probe) { Probe->Update(*GetWorld()); }
#endif
}

void ADskSpaceRenderMode::EndPlay(const EEndPlayReason::Type Reason)
{
#if DSK_WITH_REALM && DSK_WITH_STAGE
	if (Probe) { Probe->Finish(false); Probe.Reset(); }
#endif
	Super::EndPlay(Reason);
}
