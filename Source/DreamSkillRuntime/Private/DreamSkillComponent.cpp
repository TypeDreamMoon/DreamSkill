// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillComponent.h"
#include "DreamSkillScheduler.h"
#include "DreamSkillProfiler.h"
#include "DreamSkillTrackRun.h"
#include "DreamSkillSessionPrivate.h"
#include "DreamSkillAnimationDriver.h"
#include "DreamSkillCombatDriver.h"
#include "DreamSkillPresentationDriver.h"
#include "GameFramework/Actor.h"

UDreamSkillComponent::UDreamSkillComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

UDreamSkillComponent::FScope::~FScope()
{
	// An ASC delegate can fire inside a commit or a project callback. Drain it only after
	// that transaction has published (or discarded) its candidate.
	// Provider withdrawal can race a pending submission or happen inside OnDecision.
	if (Host.Pending && Host.Pending->Tracks && Host.Pending->Tracks->Revoked()) { Host.AbortPending(); }
	if (Host.DeferredEnd.IsSet())
	{
		const bool bCancelled = Host.DeferredEnd.GetValue();
		Host.DeferredEnd.Reset();
		Host.Close(bCancelled, false);
	}
	if (Host.TrackRun && Host.TrackRun->Revoked()) { Host.Close(true, true); }
	if (Host.bPairAbort)
	{
		Host.bPairAbort = false;
		Host.Close(true, true);
	}
	if (Host.bResetRequested) { Host.ResetHost(); }
	Host.bBusy = false;
	if (!Host.ClockOwner.IsValid() && Host.HasQueuedRevision()) { Host.TryInstallRevision(); }
	Host.RefreshScheduling();
}

bool UDreamSkillComponent::Equip(UDreamSkillSet* Set, UDreamSkillBackend* Adapter, FString& Error)
{
	Error.Reset();
	if (bBusy || Backend || !GetOwner() || !IsValid(Adapter) || !IsValid(Set)
		|| Adapter->OnEnded.IsBound() || Adapter->OnResolved.IsBound()
		|| (!Set->Backend.IsNone() && Set->Backend != Adapter->Kind()))
	{
		Error = TEXT("Expected an unequipped host, a valid set and a free matching backend.");
		return false;
	}
	if (!Set->Validate(Error)) { return false; }
	FScope Guard(*this);
	TMap<FName, TSharedPtr<FDreamSkillPublication>> Loaded;
	for (const auto& Pair : Set->Skills)
	{
		auto Publication = MakeShared<FDreamSkillPublication>();
		if (!Publication->Publish(Pair.Value->Definition, Error)) { return false; }
		Loaded.Add(Pair.Key, Publication);
	}
	FDreamSkillControls Ranges;
	if (!Ranges.Bind(*Set, Error)) { return false; }
	if (!Adapter->Equip(GetOwner(), *Set, Error))
	{
		Adapter->Reset();
		return false;
	}
	Backend = Adapter;
	Backend->OnEnded.BindUObject(this, &UDreamSkillComponent::Ended);
	Backend->OnResolved.BindUObject(this, &UDreamSkillComponent::Receive);
	OwnerId = FGuid::NewGuid();
	Controls = MoveTemp(Ranges);
	SetRoles = Set->RoleDeclarations;
	Equipped = MoveTemp(Loaded);
	EquippedFingerprint = Set->Fingerprint;
	EquippedFrameRate = Set->FrameRate;
	SetVersion = Set->Version;
	SetId = Set->SetId;
	SetSource = Set->SourceFile;
	return !bResetRequested;
}

bool UDreamSkillComponent::BindAnimation(UDreamSkillAnimationDriver* Driver, const UDreamSkillSet& Set)
{
	if (bBusy || Active || HasPending() || !Backend || Set.Fingerprint != EquippedFingerprint ||
		(Driver && (!IsValid(Driver) || (Driver->BoundHost.IsValid() && Driver->BoundHost != this)))) { return false; }
	if (AnimationDriver) { AnimationDriver->BoundHost.Reset(); }
	AnimationDriver = Driver;
	if (Driver) { Driver->BoundHost = this; }
	return true;
}

bool UDreamSkillComponent::BindCombat(UDreamSkillCombatDriver* Driver)
{
	if (bBusy || Active || HasPending() || !Backend) { return false; }
	if (Driver && (!IsValid(Driver) || !GetOwner() || !GetOwner()->HasAuthority() || Driver->GetOwner() != GetOwner()))
	{
		return false;
	}
	CombatDriver = Driver;
	return true;
}

bool UDreamSkillComponent::BindPresentation(UDreamSkillPresentationDriver* Driver, const UDreamSkillSet& Set)
{
	if (bBusy || Active || HasPending() || !Backend || Set.Fingerprint != EquippedFingerprint ||
		(Driver && (!IsValid(Driver) || Driver->GetOwner() != GetOwner()))) { return false; }
	FScope Guard(*this);
	if (IsValid(Presentation)) { Presentation->Detach(); }
	Presentation = Driver;
	return true;
}

void UDreamSkillComponent::NotifyPresentation(const FDreamSkillNotice& Notice)
{
	if (IsValid(Presentation) && Active && Active->IsCurrent(Notice.Handle)) { Presentation->Notify(Notice); }
}

void UDreamSkillComponent::InterruptPresentation()
{
	if (IsValid(Presentation)) { Presentation->Interrupt(); }
}

void UDreamSkillComponent::ResetHost()
{
	if (Backend)
	{
		Backend->OnEnded.Unbind();
		Backend->OnResolved.Unbind();
		AbortPending();
		Close(true, true);
		Backend->Reset();
		Backend = nullptr;
	}
	if (AnimationDriver)
	{
		AnimationDriver->BoundHost.Reset();
		AnimationDriver = nullptr;
	}
	if (IsValid(Presentation)) { Presentation->Detach(); }
	Presentation = nullptr;
	CombatDriver = nullptr;
	Eligibility = {};
	SetRoles.Reset();
	RoleProvider = nullptr;
	RoleLeases.Reset();
	Equipped.Reset();
	Controls = {};
	DropRevision();
	SetVersion = 0;
	SetId = NAME_None;
	SetSource.Reset();
	EquippedFingerprint.Reset();
	ClockOwner.Reset();
	OwnerId.Invalidate();
	bRecovering = bResetRequested = false;
}

void UDreamSkillComponent::Unequip()
{
	if (bBusy) { bResetRequested = true; return; }
	FScope Guard(*this);
	ResetHost();
}

void UDreamSkillComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	Unequip();
	Super::EndPlay(Reason);
}

void UDreamSkillComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	Unequip();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void UDreamSkillComponent::Close(bool bCancelled, bool bNotifyBackend)
{
	if (!Active) { return; }
	const auto Handle = Current();
	if (auto Run = MoveTemp(TrackRun)) { Run->Finish(bCancelled); }
	if (IsValid(Presentation))
	{
		const auto* Action = Active->GetDefinition()->FindAction(Handle.ActionId);
		Presentation->EndAction(Handle, !bCancelled && Active->GetLocalTimeMs() == Action->DurationMs);
	}
	if (IsValid(CombatDriver)) { CombatDriver->EndAction(Handle, bCancelled); }
	ElapsedBeforeAction = 0;
	if (bPlayingAnimation)
	{
		bPlayingAnimation = false;
		AnimationDriver->Stop(Handle);
	}
	Active->Finish(Handle);
	Active.Reset();
	Markers.Reset();
	NextMarker = ActiveDurationMs = 0;
	Session.Reset();
	Foreground = NAME_None;
	DeferredEnd.Reset();
	bRecovering = bCancelled;
	AbortPending();
	if (bNotifyBackend) { Backend->Stop(Handle, bCancelled); }
	OnFinished.Broadcast(Handle);
}

void UDreamSkillComponent::Ended(FDreamSkillActionHandle Handle, bool bCancelled)
{
	if (!Active || !Active->IsCurrent(Handle)) { return; }
	if (bBusy) { DeferredEnd = bCancelled; return; }
	FScope Guard(*this);
	Close(bCancelled, false);
}

bool UDreamSkillComponent::Stop(const FDreamSkillActionHandle& Expected, bool bCancelled)
{
	if (bBusy || !Active || !Active->IsCurrent(Expected)) { return false; }
	FScope Guard(*this);
	Close(bCancelled, true);
	return true;
}

bool UDreamSkillComponent::Recover()
{
	if (bBusy || !bRecovering || Active || HasPending()) { return false; }
	bRecovering = false;
	TryInstallRevision();
	return true;
}

bool UDreamSkillComponent::IsInputBlocked(FName Trigger) const
{
	return Active && Controls.IsBlocked(Foreground, Current().ActionId, Active->GetLocalTimeMs(), Trigger);
}

float UDreamSkillComponent::MoveScale() const
{
	return Active ? Controls.MoveScale(Foreground, Current().ActionId, Active->GetLocalTimeMs()) : 1.f;
}

FDreamSkillSnapshot UDreamSkillComponent::Snapshot() const
{
	FDreamSkillSnapshot State;
	State.Slot = Foreground;
	State.MovementScale = MoveScale();
	State.Handle = Current();
	State.bRecovering = bRecovering;
	if (Pending) { State.PendingId = Pending->Data.RequestId; }
	if (Active)
	{
		State.LocalMs = Active->GetLocalTimeMs();
		for (const auto& Window : Active->GetDefinition()->FindAction(State.Handle.ActionId)->Windows)
		{
			if (Window.Contains(State.LocalMs)) { State.OpenWindows.Add(Window.Id); }
		}
	}
	return State;
}

bool UDreamSkillComponent::AdvanceTo(const FDreamSkillActionHandle& Expected, int32 LocalMs)
{
	DSK_PROFILE_NAMED(Execution, Expected.ActionId);
	return AdvanceClock(Expected, LocalMs) && DispatchCombat(Expected, MAX_dbl);
}

void UDreamSkillComponent::BeginMarkers(const FDreamSkillAction& Action)
{
	// Replacing a different host from a callback cannot donate this tick to the new cast.
	if (auto* WorldClock = Scheduler.Get(); WorldClock && WorldClock->bDispatching) { WorldClock->Sleep(*this); }
	ActiveDurationMs = Action.DurationMs;
	Markers.Reset(Action.Markers.Num());
	NextMarker = 0;
	for (const auto& Marker : Action.Markers)
	{
		if (Marker.Value >= 0 && Marker.Value <= Action.DurationMs) { Markers.Add(Marker); }
	}
	Markers.Sort([](const auto& A, const auto& B)
	{
		return A.Value == B.Value ? A.Key.LexicalLess(B.Key) : A.Value < B.Value;
	});
}

bool UDreamSkillComponent::CrossMarkers(const FDreamSkillActionHandle& Expected, double ThroughMs)
{
	if (!Active || !Active->IsCurrent(Expected)) { return false; }
	while (Markers.IsValidIndex(NextMarker) && Markers[NextMarker].Value <= ThroughMs)
	{
		const auto Marker = Markers[NextMarker++];
		OnMarker.Broadcast(Expected, Marker.Key, Marker.Value);
		if (DeferredEnd.IsSet() || bResetRequested || bPairAbort) { return false; }
	}
	return true;
}

bool UDreamSkillCombatDriver::BeforeEvent(UDreamSkillComponent& Host, const FDreamSkillActionHandle& Handle, double TimeMs)
{
	return Host.CrossMarkers(Handle, TimeMs);
}

bool UDreamSkillComponent::NeedsDispatch(int32 ThroughMs) const
{
	// Clock-only actions still advance on every whole-millisecond sample so queries see
	// exact window boundaries. Avoid entering a driver transaction until a marker is due.
	return TrackRun || Session || CombatDriver || IsValid(Presentation) ||
		(Markers.IsValidIndex(NextMarker) && Markers[NextMarker].Value <= ThroughMs);
}

bool UDreamSkillComponent::DispatchCombat(const FDreamSkillActionHandle& Expected, double ExclusiveCutoffMs)
{
	if (bBusy || !Active || !Active->IsCurrent(Expected)) { return false; }
	const int32 Local = Active->GetLocalTimeMs();
	// An interruption at t excludes t, even when the next sample is later.
	const int32 VisibleMs = ExclusiveCutoffMs > Local ? Local : FMath::CeilToInt(ExclusiveCutoffMs) - 1;
	if (!NeedsDispatch(VisibleMs)) { return true; }
	FScope Guard(*this);
	FString Error;
	if (Session && VisibleMs >= 0 && (!Session->Step(VisibleMs, Error) || bResetRequested || DeferredEnd.IsSet()))
	{
		Close(true, true);
		return false;
	}
	if (TrackRun && VisibleMs >= 0 && !TrackRun->Advance(VisibleMs))
	{
		Close(true, true);
		return false;
	}
	if (CombatDriver && (!IsValid(CombatDriver) || !CombatDriver->Advance(Expected, Local, ExclusiveCutoffMs)))
	{
		Close(true, true);
		return false;
	}
	if (VisibleMs >= 0 && !CrossMarkers(Expected, VisibleMs))
	{
		Close(true, true);
		return false;
	}
	if (IsValid(Presentation) && !DeferredEnd.IsSet() && !bResetRequested)
	{
		if (VisibleMs >= 0) { Presentation->Sample(Expected, VisibleMs); }
	}
	return true;
}

bool UDreamSkillComponent::AdvanceClock(const FDreamSkillActionHandle& Expected, int32 LocalMs)
{
	if (bBusy || !Active || !Active->IsCurrent(Expected) || LocalMs < 0) { return false; }
	if (!bPlayingAnimation) { return Active->AdvanceTo(Expected, LocalMs); }
	FScope Guard(*this);
	int32 Position = 0;
	if (!AnimationDriver->Sample(Expected, LocalMs, Position) || Position < Active->GetLocalTimeMs()
		|| Position > ActiveDurationMs)
	{
		Close(true, true);
		return false;
	}
	return Active->AdvanceTo(Expected, Position);
}

void UDreamSkillComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	if (!IsWorldScheduled()) { TickSkill(DeltaTime, nullptr); }
}

void UDreamSkillComponent::TickSkill(float DeltaTime, UDreamSkillScheduler* Counters)
{
	if (bBusy || ClockOwner.IsValid() || !FMath::IsFinite(DeltaTime) || DeltaTime <= 0) { return; }
	const double Time = FMath::Min(double(MAX_int32), FractionMs + double(DeltaTime) * 1000.0);
	const int32 DeltaMs = int32(Time);
	FractionMs = Time - DeltaMs;
	const auto Handle = Current();
	AdvancePending(DeltaMs);
	if (!bAutoAdvance || !Active || !Active->IsCurrent(Handle)) { RefreshScheduling(); return; }
	const int32 Duration = ActiveDurationMs;
	const int32 Now = Active->GetLocalTimeMs();
	const int32 Next = Now + FMath::Min(DeltaMs, Duration - Now);
	if (Next > Now || bPlayingAnimation)
	{
		if (Counters && (bPlayingAnimation || NeedsDispatch(Next))) { ++Counters->DriverSamples; }
		if (AdvanceTo(Handle, Next) && Counters) { ++Counters->Samples; }
	}
	if (Active && Active->IsCurrent(Handle) && Active->GetLocalTimeMs() == Duration)
	{
		// The routing layer may synchronously take ownership here. Never stop a newer generation.
		if (ElapsedHandle != Handle)
		{
			ElapsedHandle = Handle;
			OnElapsed.Broadcast(Handle);
		}
		// A pending decision still owns this handoff. Wait for its result or timeout.
		if (!Pending) { Stop(Handle, false); }
	}
}
