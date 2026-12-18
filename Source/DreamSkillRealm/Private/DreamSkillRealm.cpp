// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillRealm.h"

#if DSK_WITH_REALM
#include "DreamRealmActorsSubsystem.h"
#include "DreamRealmSubsystem.h"
#include "DreamRealmViewSubsystem.h"
#include "Async/Async.h"
#include "Camera/CameraTypes.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "UObject/GarbageCollection.h"

namespace UE::DreamSkill::Realm
{
	// Native view serials restart at one. A delayed confirmation must not match a later play.
	static uint64 NextTicket()
	{
		check(IsInGameThread());
		static uint64 Last = 0;
		return ++Last;
	}

	// Only value channels cross the boundary. Never retain a level's blendable, MID or texture.
	static void CopyLens(const FMinimalViewInfo& Source, FMinimalViewInfo& Dest)
	{
		Dest.PostProcessBlendWeight = Source.PostProcessBlendWeight;
		const auto& In = Source.PostProcessSettings;
		auto& Out = Dest.PostProcessSettings;
		Out = FPostProcessSettings();
		Out.bOverride_AutoExposureMethod = In.bOverride_AutoExposureMethod;
		Out.AutoExposureMethod = In.AutoExposureMethod;
		Out.bOverride_AutoExposureApplyPhysicalCameraExposure = In.bOverride_AutoExposureApplyPhysicalCameraExposure;
		Out.AutoExposureApplyPhysicalCameraExposure = In.AutoExposureApplyPhysicalCameraExposure;
		Out.bOverride_AutoExposureBias = In.bOverride_AutoExposureBias;
		Out.AutoExposureBias = In.AutoExposureBias;
		Out.bOverride_AutoExposureMinBrightness = In.bOverride_AutoExposureMinBrightness;
		Out.AutoExposureMinBrightness = In.AutoExposureMinBrightness;
		Out.bOverride_AutoExposureMaxBrightness = In.bOverride_AutoExposureMaxBrightness;
		Out.AutoExposureMaxBrightness = In.AutoExposureMaxBrightness;
		Out.bOverride_DepthOfFieldFocalDistance = In.bOverride_DepthOfFieldFocalDistance;
		Out.DepthOfFieldFocalDistance = In.DepthOfFieldFocalDistance;
		Out.bOverride_DepthOfFieldFstop = In.bOverride_DepthOfFieldFstop;
		Out.DepthOfFieldFstop = In.DepthOfFieldFstop;
		Out.bOverride_DepthOfFieldMinFstop = In.bOverride_DepthOfFieldMinFstop;
		Out.DepthOfFieldMinFstop = In.DepthOfFieldMinFstop;
		Out.bOverride_BloomIntensity = In.bOverride_BloomIntensity;
		Out.BloomIntensity = In.BloomIntensity;
		Out.bOverride_SceneColorTint = In.bOverride_SceneColorTint;
		Out.SceneColorTint = In.SceneColorTint;
		Out.bOverride_VignetteIntensity = In.bOverride_VignetteIntensity;
		Out.VignetteIntensity = In.VignetteIntensity;
		Out.bOverride_MotionBlurAmount = In.bOverride_MotionBlurAmount;
		Out.MotionBlurAmount = In.MotionBlurAmount;
	}
}

struct FDreamSkillRealm::FState : TSharedFromThis<FState>
{
	TWeakObjectPtr<UObject> Owner;
	TWeakObjectPtr<UGameInstance> Game;
	TWeakObjectPtr<UWorld> Host;
	TWeakObjectPtr<AGameModeBase> Mode;
	TWeakObjectPtr<ULocalPlayer> Viewer;
	TWeakObjectPtr<APlayerController> Controller;
	TWeakObjectPtr<AActor> PresentedOver;
	TWeakObjectPtr<USkeletalMeshComponent> Mesh;
	TWeakObjectPtr<UStaticMeshComponent> Weapon;
	TWeakObjectPtr<UDreamRealmSubsystem> Realms;
	TWeakObjectPtr<UDreamRealmActorsSubsystem> Actors;
	TWeakObjectPtr<UDreamRealmViewSubsystem> Views;
	FRealmRequestId Request;
	FRealmLease Lease;
	FRealmActorHandle Actor;
	FRealmViewHandle View;
	FTransform Offset = FTransform::Identity;
	FIntPoint Size = FIntPoint::ZeroValue;
	FDreamSkillRealmSnapshot Counts;
	FTSTicker::FDelegateHandle Ticker;
	TOptional<FMinimalViewInfo> Queued;
	const uint64 Generation = UE::DreamSkill::Realm::NextTicket();
	uint64 NativeSerial = 0, Issued = 0;
	uint64 AdvanceFrame = MAX_uint64, CaptureFrame = MAX_uint64;
	int32 AbsoluteMs = 0;
	FString Failure;
	bool bClosed = false, bBusy = false;

	// View handles are opaque. Track only this adapter's winners, keyed by LocalPlayer identity.
	static TMap<TWeakObjectPtr<ULocalPlayer>, TWeakPtr<FState>>& Winners()
	{
		static TMap<TWeakObjectPtr<ULocalPlayer>, TWeakPtr<FState>> Index;
		return Index;
	}

	// Proxy construction/follow can finish a parallel pose and run arbitrary host callbacks.
	// Revoke synchronously but defer object destruction until the outer middleware call returns.
	struct FCall
	{
		FState& Entry;
		explicit FCall(FState& In) : Entry(In) { check(!Entry.bBusy); Entry.bBusy = true; }
		~FCall() { Entry.bBusy = false; if (Entry.bClosed) { Entry.Dispose(); } }
	};

	void Hide()
	{
		if (!Counts.bShown) { return; }
		Counts.bShown = false;
		if (Winners().FindRef(Viewer).Pin().Get() == this) { Winners().Remove(Viewer); }
		PresentedOver.Reset();
		if (Views.IsValid()) { Views->Hide(View); }
		++Counts.Hides;
	}

	void Dispose()
	{
		Hide();
		if (Request.IsValid() && Realms.IsValid()) { Realms->Cancel(Request); }
		if (View.IsValid() && Views.IsValid()) { Views->ReleaseView(View); }
		if (Actor.IsValid() && Actors.IsValid()) { Actors->Release(Actor); }
		if (Lease.IsValid() && Realms.IsValid()) { Realms->Release(Lease); }
		Request = {};
		Actor = {};
		Lease = {};
		View = {};
		Queued.Reset();
		Counts.bStageOwned = false;
	}

	void Close()
	{
		if (bClosed) { return; }
		bClosed = true;
		FTSTicker::RemoveTicker(Ticker);
		if (!bBusy) { Dispose(); }
	}

	bool Fail(FString Reason)
	{
		if (!bClosed) { Failure = MoveTemp(Reason); Close(); }
		return false;
	}

	bool HostLive() const
	{
		auto* PC = Controller.Get();
		auto* World = Host.Get();
		return World && !World->bIsTearingDown && Owner.IsValid() && Game.IsValid() && Game->GetWorld() == World &&
			!Mode.IsStale() && World->GetAuthGameMode() == Mode.Get() && (!Mode.IsValid() || !Mode->IsActorBeingDestroyed()) &&
			Viewer.IsValid() && Game->GetLocalPlayers().Contains(Viewer.Get()) && PC && !PC->IsActorBeingDestroyed() &&
			PC->IsLocalPlayerController() && PC->GetWorld() == World && Viewer->GetPlayerController(World) == PC &&
			Mesh.IsValid() && Mesh->IsRegistered() && Mesh->GetWorld() == World && !Weapon.IsStale() &&
			Realms.IsValid() && Actors.IsValid() && Views.IsValid();
	}

	bool Live()
	{
		if (bClosed || bBusy) { return false; }
		if (!HostLive()) { return Fail(TEXT("Host, game mode, viewer or source was lost.")); }
		if (!Lease.IsValid()) { return false; }
		auto* Scene = Realms->Resolve(Lease);
		if (!Scene || Scene == Host.Get() || !Realms->IsOwned(Lease) || Scene->GetGameInstance() ||
			Scene->GetAuthGameMode() || Scene->GetNetDriver() || Scene->GetNumPlayerControllers() || Scene->ShouldTick())
		{
			return Fail(TEXT("The independent presentation world is no longer isolated."));
		}
		if (!Actors->Resolve(Actor)) { return Fail(TEXT("The visual proxy or its source was lost.")); }
		if (View.IsValid() && !Views->Inspect(View).bValid) { return Fail(TEXT("The presentation view was invalidated.")); }
		if (Counts.bShown && (!PresentedOver.IsValid() || Controller->GetViewTarget() != PresentedOver.Get()))
		{
			return Fail(TEXT("Another camera took over the local view."));
		}
		return !bClosed;
	}

	void Complete(const FRealmResult& Result)
	{
		Request = {};
		if (!Result.bSuccess)
		{
			FString Reason = Result.Reason.IsEmpty() ? TEXT("Realm acquisition failed.") : Result.Reason;
			if (!Result.Diagnostics.IsEmpty()) { Reason += TEXT(" ") + FString::Join(Result.Diagnostics, TEXT(" | ")); }
			Fail(MoveTemp(Reason));
			return;
		}
		Lease = Result.Lease;
		if (!HostLive() || !Realms->IsOwned(Lease) || Realms->Resolve(Lease) == Host.Get())
		{
			Fail(TEXT("Invalid viewer or realm at publication."));
			return;
		}
		{
			FCall Call(*this);
			Actor = Actors->CreateProxy(Lease, Mesh.Get(), Weapon.Get(), Offset);
			if (!Actor.IsValid()) { Fail(TEXT("Unable to create a visual proxy from the evaluated host pose.")); }
		}
		Live();
	}

	bool ClockReady()
	{
		Counts.Seconds = Realms->GetClock(Lease).Seconds;
		return Counts.Seconds + 1.e-7 >= double(AbsoluteMs) / 1000.;
	}

	bool Submit(const FMinimalViewInfo& POV)
	{
		FCall Call(*this);
		if (!View.IsValid())
		{
			FRealmViewDesc Desc;
			Desc.POV = POV;
			Desc.Viewer = Viewer.Get();
			Desc.Size = Size;
			FString Error;
			View = Views->CreateView(Lease, Desc, Error);
			if (!View.IsValid()) { return Fail(Error.IsEmpty() ? FString(TEXT("Realm view creation failed.")) : Error); }
		}
		else if (!Views->SetPOV(View, POV)) { return Fail(TEXT("Invalid realm camera or output.")); }
		if (bClosed) { return false; }
		if (!Views->Capture(View)) { return Fail(TEXT("Could not submit the realm frame.")); }
		CaptureFrame = GFrameCounter;
		++Counts.Captures;
		NativeSerial = Views->Inspect(View).Serial;
		Counts.Serial = UE::DreamSkill::Realm::NextTicket();
		return !bClosed;
	}

	bool Pump(float)
	{
		if (Live() && Queued && ClockReady() && CaptureFrame != GFrameCounter)
		{
			FMinimalViewInfo POV = MoveTemp(*Queued);
			Queued.Reset();
			Submit(POV);
		}
		return !bClosed;
	}
};

FDreamSkillRealm::~FDreamSkillRealm()
{
	if (!State || State->bClosed) { return; }
	if (IsInGameThread() && !IsGarbageCollecting()) { Release(); }
	else { AsyncTask(ENamedThreads::GameThread, [Old = MoveTemp(State)] { Old->Close(); }); }
}

bool FDreamSkillRealm::Available()
{
	return !IsRunningDedicatedServer() && FApp::CanEverRender() &&
		FModuleManager::Get().IsModuleLoaded(TEXT("DreamRealmRuntime")) &&
		FModuleManager::Get().IsModuleLoaded(TEXT("DreamRealmActors")) &&
		FModuleManager::Get().IsModuleLoaded(TEXT("DreamRealmRendering"));
}

bool FDreamSkillRealm::Prepare(UObject* Owner, ULocalPlayer* Viewer, USkeletalMeshComponent* Mesh, UStaticMeshComponent* Weapon,
	TSoftObjectPtr<UWorld> Map, const FTransform& SourceToRealm, FIntPoint Size, FString& Error)
{
	check(IsInGameThread());
	Error.Reset();
	const auto Current = MakeShared<FState>();
	auto Old = MoveTemp(State);
	State = Current;
	if (Old) { Old->Close(); }
	auto Reject = [&](const TCHAR* Reason) { Error = Reason; return Current->Fail(Error); };
	if (Current->bClosed || !Available()) { return Reject(TEXT("Local presentation is unavailable.")); }
	auto* Host = IsValid(Mesh) ? Mesh->GetWorld() : nullptr;
	auto* Game = Host ? Host->GetGameInstance() : nullptr;
	if (!IsValid(Owner) || !IsValid(Viewer) || !Game || Host->GetNetMode() == NM_DedicatedServer ||
		(Owner->GetWorld() && Owner->GetWorld() != Host) || !SourceToRealm.IsValid() || Size.X <= 0 || Size.Y <= 0 ||
		(Weapon && (!IsValid(Weapon) || Weapon->GetAttachParent() != Mesh)))
	{
		return Reject(TEXT("Invalid host, local viewer, source, attached prop or output size."));
	}
	Current->Owner = Owner;
	Current->Viewer = Viewer;
	Current->Game = Game;
	Current->Host = Host;
	Current->Mode = Host->GetAuthGameMode();
	Current->Controller = Viewer->GetPlayerController(Host);
	Current->Mesh = Mesh;
	Current->Weapon = Weapon;
	Current->Offset = SourceToRealm;
	Current->Size = Size;
	Current->Realms = Game->GetSubsystem<UDreamRealmSubsystem>();
	Current->Actors = Game->GetSubsystem<UDreamRealmActorsSubsystem>();
	Current->Views = Game->GetSubsystem<UDreamRealmViewSubsystem>();
	if (!Current->HostLive()) { return Reject(TEXT("DreamRealm requires a live host, local player and all three services.")); }

	using ECap = ERealmCapability;
	FRealmRequest Desc;
	Desc.Label = TEXT("DreamSkill");
	Desc.Purpose = ERealmPurpose::Presentation;
	Desc.Backend = ERealmBackend::Auto;
	Desc.Clock = ERealmClock::ExternalClock;
	Desc.Required = {ECap::IndependentScene, ECap::ExplicitCamera, ECap::ExternalClock, ECap::ActorLifecycle};
	Desc.Forbidden = {ECap::PlayerTransfer, ECap::CombatCollision, ECap::NetworkAuthority};
	Desc.Map = Map;
	Desc.bAllowPool = false;
	const TWeakPtr<FState> Weak = Current;
	const auto Service = Current->Realms;
	Current->Request = Service->AcquireAsync(Owner, Desc, FRealmCompletion::CreateLambda([Weak, Service](const FRealmResult& Result)
	{
		const auto Entry = Weak.Pin();
		if (!Entry || Entry->bClosed || Entry->Request != Result.RequestId)
		{
			if (Result.bSuccess && Service.IsValid()) { Service->Release(Result.Lease); }
			return;
		}
		Entry->Complete(Result);
	}));
	if (Current->bClosed || !Current->Request.IsValid())
	{
		if (Current->Request.IsValid()) { Service->Cancel(Current->Request); }
		if (!Current->Failure.IsEmpty()) { Error = Current->Failure; return false; }
		return Reject(TEXT("DreamRealm rejected the request."));
	}
	Current->Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(Current, &FState::Pump));
	return true;
}

bool FDreamSkillRealm::WorldReady() const
{
	const auto S = State;
	return S && S->Live();
}

bool FDreamSkillRealm::Failed() const { return State && !State->Failure.IsEmpty(); }
FString FDreamSkillRealm::LastError() const { return State ? State->Failure : FString(); }
UWorld* FDreamSkillRealm::World() const
{
	const auto S = State;
	return S && S->Live() ? S->Realms->Resolve(S->Lease) : nullptr;
}

AActor* FDreamSkillRealm::Proxy() const
{
	const auto S = State;
	return S && S->Live() ? S->Actors->Resolve(S->Actor) : nullptr;
}

bool FDreamSkillRealm::Follow()
{
	const auto S = State;
	if (!S || !S->Live() || S->Counts.bStageOwned || S->Queued) { return false; }
	FState::FCall Call(*S);
	if (!S->Actors->Follow(S->Actor)) { return S->Fail(TEXT("The realm could not follow the host pose.")); }
	return !S->bClosed;
}

bool FDreamSkillRealm::TakeOver()
{
	const auto S = State;
	if (!S || !S->Live() || S->Counts.bStageOwned || S->Queued) { return false; }
	if (!S->Actors->TakeOver(S->Actor)) { return S->Fail(TEXT("The stage could not take control of the proxy.")); }
	S->Counts.bStageOwned = true;
	return true;
}

bool FDreamSkillRealm::SetStagePose(const FTransform& MeshWorld, TConstArrayView<FTransform> LocalBones)
{
	const auto S = State;
	if (!S || !S->Live() || !S->Counts.bStageOwned || S->Queued) { return false; }
	FState::FCall Call(*S);
	if (!S->Actors->SetStagePose(S->Actor, MeshWorld, LocalBones)) { return S->Fail(TEXT("Invalid stage pose or bone order.")); }
	return !S->bClosed;
}

bool FDreamSkillRealm::MatchCamera(const FMinimalViewInfo& Host, FMinimalViewInfo& Realm) const
{
	const auto S = State;
	FMinimalViewInfo Mapped;
	if (!S || !S->Live() || !S->Actors->MatchCamera(S->Actor, Host, Mapped)) { return false; }
	UE::DreamSkill::Realm::CopyLens(Host, Mapped);
	Realm = MoveTemp(Mapped);
	return true;
}

bool FDreamSkillRealm::Advance(int32 AbsoluteMs)
{
	const auto S = State;
	if (!S || !S->Live() || S->Queued || AbsoluteMs <= S->AbsoluteMs || S->AdvanceFrame == GFrameCounter || !S->ClockReady()) { return false; }
	FState::FCall Call(*S);
	// A queued tick can have consumed this frame's budget before the adapter was called.
	if (!S->Realms->Advance(S->Lease, double(AbsoluteMs) / 1000.) || S->bClosed) { return false; }
	S->AbsoluteMs = AbsoluteMs;
	S->AdvanceFrame = GFrameCounter;
	++S->Counts.Advances;
	S->ClockReady();
	return true;
}

bool FDreamSkillRealm::Capture(const FMinimalViewInfo& RealmPOV)
{
	const auto S = State;
	if (!S || !S->Live() || S->Queued || S->CaptureFrame == GFrameCounter) { return false; }
	if (S->View.IsValid())
	{
		const auto Frame = S->Views->Inspect(S->View);
		// Protect unverified content. Confirmed outputs support ordered refreshes without a GPU stall.
		if (!Frame.bReady && Frame.bPending) { return false; }
	}
	FMinimalViewInfo POV = RealmPOV;
	UE::DreamSkill::Realm::CopyLens(RealmPOV, POV);
	if (!S->ClockReady())
	{
		S->Queued.Emplace(MoveTemp(POV));
		return true;
	}
	return S->Submit(POV);
}

UTextureRenderTarget2D* FDreamSkillRealm::Candidate(uint64& Serial) const
{
	Serial = 0;
	const auto S = State;
	if (!S || !S->Live() || S->Queued || !S->View.IsValid()) { return nullptr; }
	const auto Frame = S->Views->Inspect(S->View);
	if (Frame.Serial != S->NativeSerial) { return nullptr; }
	if (Frame.Candidate) { Serial = S->Issued = S->Counts.Serial; }
	return Frame.Candidate;
}

bool FDreamSkillRealm::Confirm(uint64 Serial)
{
	const auto S = State;
	if (!Serial || !S || !S->Live() || S->Queued || !S->View.IsValid()) { return false; }
	const auto Frame = S->Views->Inspect(S->View);
	if (S->Issued != Serial || S->Counts.Serial != Serial || Frame.Serial != S->NativeSerial ||
		!Frame.Candidate || !S->Views->Confirm(S->View, Frame.Serial)) { return false; }
	if (!Frame.bReady) { ++S->Counts.Confirmations; }
	return true;
}

UTextureRenderTarget2D* FDreamSkillRealm::Output() const
{
	const auto S = State;
	return S && S->Live() && S->View.IsValid() ? S->Views->Inspect(S->View).Output : nullptr;
}

bool FDreamSkillRealm::Ready() const { return Output() != nullptr; }
bool FDreamSkillRealm::IsShown() const
{
	const auto S = State;
	return S && S->Live() && S->Counts.bShown;
}

bool FDreamSkillRealm::Show()
{
	const auto S = State;
	if (!S || !S->Live() || !S->View.IsValid() || !S->Views->Inspect(S->View).bReady) { return false; }
	if (S->Counts.bShown) { return true; }
	const auto Old = FState::Winners().FindRef(S->Viewer).Pin();
	if (Old && Old->Generation > S->Generation) { S->Close(); return false; }
	S->PresentedOver = S->Controller->GetViewTarget();
	if (S->bClosed) { return false; }
	if (!S->PresentedOver.IsValid() || !S->Views->Show(S->View)) { return S->Fail(TEXT("Local realm overlay unavailable.")); }
	FState::Winners().Add(S->Viewer, S);
	S->Counts.bShown = true;
	++S->Counts.Shows;
	if (Old && Old != S) { Old->Close(); }
	return !S->bClosed;
}

void FDreamSkillRealm::Hide()
{
	const auto S = State;
	if (S) { S->Hide(); }
}

void FDreamSkillRealm::Release()
{
	const auto S = State;
	if (S) { S->Close(); }
}

FDreamSkillRealmSnapshot FDreamSkillRealm::Snapshot() const
{
	const auto S = State;
	if (!S) { return {}; }
	if (S->Live()) { S->ClockReady(); }
	auto Out = S->Counts;
	Out.bQueued = S->Queued.IsSet();
	if (S->Realms.IsValid())
	{
		const auto Stats = S->Realms->GetStats();
		Out.Active = Stats.Active;
		Out.Pending = Stats.Pending;
	}
	if (S->Actors.IsValid()) { Out.Actors = S->Actors->NumActors(); }
	if (S->Views.IsValid())
	{
		Out.Views = S->Views->NumViews();
		Out.Bytes = S->Views->GetTargetBytes();
		const auto Frame = S->Views->Inspect(S->View);
		Out.bPendingFrame = S->Queued.IsSet() || Frame.bPending;
		Out.bReady = Frame.bReady;
	}
	return Out;
}
#endif
