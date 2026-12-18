// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillLocalView.h"
#include "DreamSkillViewer.h"
#include "Async/Async.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Player.h"
#include "Engine/World.h"
#include "GameDelegates.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "UObject/GarbageCollection.h"

struct FDreamSkillLocalViewState
{
	FDreamSkillActionHandle Handle;
	FDreamSkillViewSpec Spec;
	TWeakObjectPtr<UDreamSkillLocalViewRegistry> Registry;
	TWeakObjectPtr<APlayerController> Controller;
	TWeakObjectPtr<UPlayer> Player;
	TWeakObjectPtr<APlayerCameraManager> Manager;
	TWeakObjectPtr<AActor> Original;
	TWeakObjectPtr<ACameraActor> Shot;
	TWeakObjectPtr<AHUD> Hidden;
	FDelegateHandle ControllerChanged;
	TFunction<void()> StopDirector;
	int32 LastMs = INDEX_NONE;
	bool bMove = false, bLook = false, bStopped = false;

	bool OwnsSlot() const
	{
		const auto* Index = Registry.Get();
		const auto* PC = Controller.Get();
		return !bStopped && Index && !Index->bClosed && PC && !PC->IsActorBeingDestroyed() &&
			PC->GetWorld() == Index->GetWorld() && PC->IsLocalPlayerController() && !Player.IsStale() && PC->Player.Get() == Player.Get() &&
			Manager.IsValid() && Manager.Get() == PC->PlayerCameraManager.Get() && Index->Slots.FindRef(Controller).Pin().Get() == this;
	}

	bool Active() const
	{
		return OwnsSlot() && Shot.IsValid() && !Shot->IsActorBeingDestroyed() &&
			Manager->ViewTarget.Target == Shot.Get() && !Manager->PendingViewTarget.Target;
	}

	bool Supersedes(const FDreamSkillActionHandle& Other) const
	{
		return !bStopped && Handle.Owner == Other.Owner && Handle.ExecutionId == Other.ExecutionId && Handle.Generation >= Other.Generation;
	}

	void Stop(bool bRestoreView = true)
	{
		if (bStopped) { return; }
		bStopped = true;
		auto* Index = Registry.Get();
		if (Index && Index->Slots.FindRef(Controller).Pin().Get() == this) { Index->Slots.Remove(Controller); }
		if (auto* Local = Cast<ULocalPlayer>(Player.Get())) { Local->OnPlayerControllerChanged().Remove(ControllerChanged); }
		// Release all non-camera state before SetViewTarget: its delegates can start a replacement.
		if (auto* Hud = Hidden.Get(); Hud && !Hud->bShowHUD) { Hud->bShowHUD = true; }
		auto* PC = Controller.Get();
		auto* Camera = Shot.Get();
		if (PC && !PC->IsActorBeingDestroyed())
		{
			if (bMove) { PC->SetIgnoreMoveInput(false); }
			if (bLook) { PC->SetIgnoreLookInput(false); }
			if (bRestoreView && Camera && Manager.IsValid() && PC->PlayerCameraManager == Manager.Get() &&
				PC->GetViewTarget() == Camera && PC->GetWorld() && !PC->GetWorld()->bIsTearingDown)
			{
				AActor* Back = Original.Get();
				if (!Back || Back->IsActorBeingDestroyed() || Back->GetWorld() != PC->GetWorld()) { Back = PC->GetPawn(); }
				PC->SetViewTarget(Back ? Back : PC);
			}
		}
		if (StopDirector)
		{
			auto Close = MoveTemp(StopDirector);
			Close();
			return;
		}
		if (!IsValid(Camera) || Camera->IsActorBeingDestroyed() || !Camera->GetWorld() || Camera->GetWorld()->bIsTearingDown) { return; }
		// An external blend still needs its outgoing shot. Let it retire when that transition ends.
		if (Manager.IsValid() && Manager->ViewTarget.Target == Camera && Manager->PendingViewTarget.Target &&
			Manager->PendingViewTarget.Target != Camera && Manager->BlendTimeToGo > 0.f)
		{
			Camera->SetLifeSpan(Manager->BlendTimeToGo + .1f);
		}
		else { Camera->Destroy(); }
	}
};

void UDreamSkillLocalViewRegistry::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	TargetChanged = FGameDelegates::Get().GetViewTargetChangedDelegate().AddUObject(this, &UDreamSkillLocalViewRegistry::OnTargetChanged);
	ActorDestroyed = GetWorld()->AddOnActorDestroyedHandler(FOnActorDestroyed::FDelegate::CreateUObject(this, &UDreamSkillLocalViewRegistry::OnDestroyed));
}

void UDreamSkillLocalViewRegistry::OnTargetChanged(APlayerController* Viewer, AActor* Previous, AActor* Next)
{
	const auto Current = Slots.FindRef(Viewer).Pin();
	if (Current && Previous && Current->Shot.Get() == Previous && Next != Previous)
	{
		Current->Stop(false);
	}
}

void UDreamSkillLocalViewRegistry::OnDestroyed(AActor* Actor)
{
	if (Slots.IsEmpty()) { return; }
	auto* PC = Cast<APlayerController>(Actor);
	if (!PC) { PC = Cast<APlayerController>(Actor->GetOwner()); }
	if (!PC) { return; }
	const auto Current = Slots.FindRef(PC).Pin();
	if (Current && (Actor == PC || Actor == Current->Shot.Get() || Actor == Current->Manager.Get()))
	{
		Current->Stop(Actor == Current->Shot.Get());
	}
}

void UDreamSkillLocalViewRegistry::Shutdown()
{
	if (bClosed) { return; }
	bClosed = true;
	FGameDelegates::Get().GetViewTargetChangedDelegate().Remove(TargetChanged);
	GetWorld()->RemoveOnActorDestroyedHandler(ActorDestroyed);
	auto Pending = MoveTemp(Slots);
	for (const auto& Pair : Pending)
	{
		if (const auto Current = Pair.Value.Pin()) { Current->Stop(); }
	}
}

void UDreamSkillLocalViewRegistry::OnWorldEndPlay(UWorld& InWorld)
{
	Shutdown();
	Super::OnWorldEndPlay(InWorld);
}

void UDreamSkillLocalViewRegistry::Deinitialize()
{
	Shutdown();
	Super::Deinitialize();
}

FDreamSkillLocalView::~FDreamSkillLocalView()
{
	if (!State) { return; }
	auto Old = MoveTemp(State);
	if (IsInGameThread() && !IsGarbageCollecting()) { Old->Stop(); }
	else { AsyncTask(ENamedThreads::GameThread, [Old = MoveTemp(Old)] { Old->Stop(); }); }
}

bool FDreamSkillLocalView::Begin(APlayerController* Viewer, const FDreamSkillActionHandle& Handle,
	const FDreamSkillViewSpec& Spec, FString& Error, TFunction<ACameraActor*()> StartDirector, TFunction<void()> StopDirector)
{
	Error.Reset();
	UWorld* World = IsValid(Viewer) ? Viewer->GetWorld() : nullptr;
	if (bStarting || !World || World->bIsTearingDown || World->GetNetMode() == NM_DedicatedServer ||
		Viewer->IsActorBeingDestroyed() || !Viewer->IsLocalPlayerController() || !IsValid(Viewer->PlayerCameraManager.Get()) ||
		!Handle.Owner.IsValid() || !Handle.ExecutionId.IsValid() || !Handle.Generation || Handle.ActionId.IsNone() ||
		Handle.Version <= 0 || !Spec.bEnabled)
	{
		Error = TEXT("A local view requires a live local controller, camera manager and enabled action.");
		return false;
	}
	if (!Spec.Validate(Spec.RecoverMs, Error)) { return false; }
	auto* Index = World->GetSubsystem<UDreamSkillLocalViewRegistry>();
	if (!Index || Index->bClosed) { Error = TEXT("Local view world is unavailable."); return false; }
	const auto Occupant = Index->Slots.FindRef(Viewer).Pin();
	if ((Occupant && Occupant->Supersedes(Handle)) || (State && State->Supersedes(Handle)))
	{
		Error = TEXT("Duplicate or stale local view.");
		return false;
	}

	TGuardValue<bool> Guard(bStarting, true);
	const auto Current = MakeShared<FDreamSkillLocalViewState>();
	Current->Controller = Viewer;
	Current->Player = Viewer->Player.Get();
	Current->Manager = Viewer->PlayerCameraManager.Get();
	Current->Registry = Index;
	Current->Handle = Handle;
	Current->Spec = Spec;
	auto Old = MoveTemp(State);
	State = Current;
	if (Old) { Old->Stop(); }
	if (Occupant) { Occupant->Stop(); }
	auto Interrupted = [&]()
	{
		Current->Stop();
		Error = TEXT("Local view was interrupted or the camera could not be created.");
		return false;
	};
	// Releasing an old target can synchronously start a third play. It owns the newer request.
	if (Current->bStopped || !IsValid(Viewer) || !IsValid(Index) || Index->bClosed || Index->Slots.FindRef(Viewer).IsValid())
	{
		return Interrupted();
	}
	Index->Slots.Add(Viewer, Current);
	if (auto* Local = Cast<ULocalPlayer>(Current->Player.Get()))
	{
		const TWeakPtr<FDreamSkillLocalViewState> Weak = Current;
		Current->ControllerChanged = Local->OnPlayerControllerChanged().AddLambda([Weak](APlayerController* NewPC)
		{
			if (const auto Live = Weak.Pin(); Live && Live->Controller.Get() != NewPC) { Live->Stop(); }
		});
	}
	Current->Original = Viewer->GetViewTarget();
	if (!Current->OwnsSlot()) { return Interrupted(); }
	FActorSpawnParameters Params;
	Params.Owner = Viewer;
	Params.ObjectFlags = RF_Transient;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* Shot = StartDirector ? StartDirector() : World->SpawnActor<ACameraActor>(Params);
	if (Current->bStopped && StopDirector) { StopDirector(); return false; }
	Current->StopDirector = MoveTemp(StopDirector);
	if (!IsValid(Shot) || !Current->OwnsSlot())
	{
		if (IsValid(Shot) && !Current->StopDirector) { Shot->Destroy(); }
		return Interrupted();
	}
	Current->Shot = Shot;
	if (Spec.bHideHUD)
	{
		if (auto* Hud = Viewer->GetHUD(); IsValid(Hud) && Hud->bShowHUD)
		{
			Current->Hidden = Hud;
			Hud->bShowHUD = false;
		}
	}
	if (Spec.bBlockMove) { Current->bMove = true; Viewer->SetIgnoreMoveInput(true); }
	if (!Current->OwnsSlot()) { return Interrupted(); }
	if (Spec.bBlockLook) { Current->bLook = true; Viewer->SetIgnoreLookInput(true); }
	if (!Current->OwnsSlot()) { return Interrupted(); }
	if (Viewer->GetViewTarget() != Shot) { Viewer->SetViewTarget(Shot); }
	if (!Current->Active()) { return Interrupted(); }
	return true;
}

bool FDreamSkillLocalView::Sample(const FDreamSkillActionHandle& Expected, int32 LocalMs, const FMinimalViewInfo& Camera)
{
	const auto Current = State;
	if (!Current || Current->bStopped || Current->Handle != Expected || LocalMs < 0 || LocalMs < Current->LastMs) { return false; }
	if (!Current->Active()) { Current->Stop(); return false; }
	const auto Frame = FDreamSkillViewer::Evaluate(Current->Spec, EDreamSkillViewPolicy::Authored, LocalMs);
	if (LocalMs >= Current->Spec.RecoverMs) { Current->Stop(); return true; }
	if (Camera.Location.ContainsNaN() || Camera.Rotation.ContainsNaN() || !FMath::IsFinite(Camera.FOV) ||
		Camera.FOV <= 0.f || Camera.FOV >= 180.f || !FMath::IsFinite(Camera.PostProcessBlendWeight))
	{
		Current->Stop();
		return false;
	}
	Current->LastMs = LocalMs;
	auto* Shot = Current->Shot.Get();
	Shot->SetActorLocationAndRotation(Camera.Location, Camera.Rotation);
	if (!Current->Active()) { Current->Stop(); return false; }
	auto* Lens = Shot->GetCameraComponent();
	if (!IsValid(Lens)) { Current->Stop(); return false; }
	Lens->SetFieldOfView(Camera.FOV);
	Lens->SetUseFieldOfViewForLOD(Camera.bUseFieldOfViewForLOD);
	Lens->SetProjectionMode(Camera.ProjectionMode);
	Lens->SetOrthoWidth(Camera.OrthoWidth);
	Lens->SetConstraintAspectRatio(Camera.bConstrainAspectRatio);
	Lens->SetAspectRatio(Camera.AspectRatio);
	Lens->bOverrideAspectRatioAxisConstraint = Camera.AspectRatioAxisConstraint.IsSet();
	if (Camera.AspectRatioAxisConstraint) { Lens->SetAspectRatioAxisConstraint(*Camera.AspectRatioAxisConstraint); }
	// Start from the supplied POV every frame. Repeated samples never accumulate EV or blend weights.
	Lens->PostProcessSettings = Camera.PostProcessSettings;
	Lens->SetPostProcessBlendWeight(Camera.PostProcessBlendWeight);
	if (Frame.Exposure != 0.f)
	{
		if (Camera.PostProcessBlendWeight <= 0.f)
		{
			Lens->PostProcessSettings = FPostProcessSettings();
			Lens->SetPostProcessBlendWeight(1.f);
		}
		Lens->PostProcessSettings.bOverride_AutoExposureBias = true;
		Lens->PostProcessSettings.AutoExposureBias = Camera.PostProcessSettings.AutoExposureBias + Frame.Exposure;
	}
	return true;
}

void FDreamSkillLocalView::ClearExposure(const FDreamSkillActionHandle& Expected)
{
	if (State && State->Handle == Expected) { State->Spec.Mode = EDreamSkillViewMode::World; }
}

void FDreamSkillLocalView::End(const FDreamSkillActionHandle& Expected)
{
	if (State && State->Handle == Expected)
	{
		auto Old = MoveTemp(State);
		Old->Stop();
	}
}

bool FDreamSkillLocalView::IsActive() const { return State && State->Active(); }
AActor* FDreamSkillLocalView::CameraActor() const { return IsActive() ? State->Shot.Get() : nullptr; }
AActor* FDreamSkillLocalView::OriginalTarget() const { return IsActive() ? State->Original.Get() : nullptr; }
