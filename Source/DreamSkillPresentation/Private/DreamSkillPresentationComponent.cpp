// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillPresentationComponent.h"
#include "DreamSkillProfiler.h"
#include "DreamSkillComponent.h"
#include "DreamSkillEffectPlayer.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

#if DSK_WITH_STAGE
#include "DreamStageAsset.h"
#endif

UDreamSkillPresentationComponent::UDreamSkillPresentationComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

bool UDreamSkillPresentationComponent::Bind(UDreamSkillComponent* Host, const UDreamSkillSet* Set)
{
	if (!IsValid(Host) || !IsValid(Set) || (Bound.IsValid() && Bound.Get() != Host)
		|| !Host->BindPresentation(this, *Set)) { return false; }
	Bound = Host;
	OnRevision(*Set);
	Missing = 0;
	return true;
}

void UDreamSkillPresentationComponent::OnRevision(const UDreamSkillSet& Set)
{
	ClearPreloads();
	// Already started directors retain their original playback and restore handles.
	ClearPrewarms();
	SpaceActions.Reset();
	for (const auto& Slot : Set.Skills)
	{
		if (!IsValid(Slot.Value.Get())) { continue; }
		for (const auto& Action : Slot.Value->Definition.Actions)
		{
			if (Action.Space.bEnabled)
			{
				const FName Key(*(Slot.Key.ToString() + TEXT(".") + Action.Id.ToString()));
				SpaceActions.Add(Key, MakeShared<FDreamSkillAction>(Action));
			}
		}
	}
	Stages = Set.Stages;
	DefaultRoles = Set.Roles;
	QueueWarmups();
}

void UDreamSkillPresentationComponent::ResolveRoles(const FDreamSkillAction& Action)
{
	Roles = Actors;
	Roles.Add(TEXT("Self"), GetOwner());
	Sockets.Reset();
	auto BindOne = [&](FName Name, FName Symbol)
	{
		if (Actors.FindRef(Name).IsValid()) { return; }
		FString Text = Symbol.ToString();
		Text.RemoveSpacesInline();
		if (Text.RemoveFromStart(TEXT("Socket(Self,")) && Text.RemoveFromEnd(TEXT(")")) && !Text.IsEmpty())
		{
			Sockets.Add(Name, FName(*Text));
			Roles.Add(Name, GetOwner());
			return;
		}
		AActor* Actor = Actors.FindRef(Symbol).Get();
		if (Symbol == TEXT("Self")) { Actor = GetOwner(); }
		else if (Symbol == TEXT("TargetOrSelf"))
		{
			Actor = Actors.FindRef(TEXT("Target")).Get();
			if (!Actor) { Actor = GetOwner(); }
		}
		Roles.Add(Name, Actor);
	};
	for (const auto& Pair : DefaultRoles) { BindOne(Pair.Key, Pair.Value); }
	for (const auto& Pair : Action.Roles) { BindOne(Pair.Key, Pair.Value); }
}

TMap<FName, AActor*> UDreamSkillPresentationComponent::LiveRoles() const
{
	TMap<FName, AActor*> Result;
	for (const auto& Pair : Roles)
	{
		if (auto* Actor = Pair.Value.Get(); Actor && Actor->GetWorld() == GetWorld()) { Result.Add(Pair.Key, Actor); }
	}
	return Result;
}

bool UDreamSkillPresentationComponent::Locate(FName Role, FDreamSkillFeedback& Cue, USceneComponent*& Anchor) const
{
	AActor* Actor = Role.IsNone() ? GetOwner() : Roles.FindRef(Role).Get();
	if (!IsValid(Actor) || Actor->GetWorld() != GetWorld()) { return false; }
	Cue.Actor = Actor;
	Cue.Socket = Sockets.FindRef(Role);
	Anchor = Actor->GetRootComponent();
	if (Cue.Socket.IsNone())
	{
		Cue.Point = Actor->GetActorLocation();
		return true;
	}
	Anchor = SocketSources.FindRef(Role).Get();
	if (!Anchor)
	{
		TInlineComponentArray<USceneComponent*> Parts(Actor);
		for (USceneComponent* Part : Parts)
		{
			if (Part->DoesSocketExist(Cue.Socket))
			{
				if (Anchor) { return false; } // A shared skeleton name needs an explicit source.
				Anchor = Part;
			}
		}
	}
	if (!IsValid(Anchor) || Anchor->GetOwner() != Actor || !Anchor->DoesSocketExist(Cue.Socket)) { return false; }
	Cue.Point = Anchor->GetSocketLocation(Cue.Socket);
	return !Cue.Point.ContainsNaN();
}

bool UDreamSkillPresentationComponent::SetViewer(APlayerController* Viewer, EDreamSkillViewPolicy Policy)
{
	if (Current.ExecutionId.IsValid() || !IsValid(Viewer) || !Viewer->IsLocalController() ||
		Viewer->GetWorld() != GetWorld() || Policy > EDreamSkillViewPolicy::LowBudget) { return false; }
	CancelPrewarm(Viewer);
	ViewPolicies.Add(Viewer, Policy);
	return true;
}

bool UDreamSkillPresentationComponent::ClearViewers()
{
	if (Current.ExecutionId.IsValid()) { return false; }
	ClearPrewarms();
	Mixes.Reset();
	ViewPolicies.Reset();
	return true;
}

bool UDreamSkillPresentationComponent::IsViewing(const APlayerController* Viewer) const
{
	return IsValid(Viewer) && LocalViews.ContainsByPredicate([&](const auto& Entry)
	{
		return Entry.Controller.Get() == Viewer && Entry.Playback->IsPlaying();
	});
}

bool UDreamSkillPresentationComponent::IsPlaying() const
{
	return bLocalOnly ? LocalViews.ContainsByPredicate([](const auto& Entry) { return Entry.Playback->IsPlaying(); })
		: Player.IsPlaying();
}

bool UDreamSkillPresentationComponent::SkipViewer(const FDreamSkillActionHandle& Handle, APlayerController* Viewer)
{
	if (Current != Handle || !IsViewing(Viewer)) { return false; }
	for (const auto& Entry : LocalViews)
	{
		if (Entry.Controller.Get() == Viewer)
		{
			const auto Playback = Entry.Playback;
			const auto Space = Entry.Space;
			const auto LocalEffects = Entry.Effects;
			if (LocalEffects) { LocalEffects->Stop(); }
			if (Space) { Space->Stop(); }
			Playback->Stop(Handle);
			RetireEffects();
			return true;
		}
	}
	return false;
}

void UDreamSkillPresentationComponent::BeginViews(const FDreamSkillRequest& Request, UDataAsset* Stage)
{
	bLocalOnly = true;
	auto Targets = ViewPolicies;
	if (Targets.IsEmpty())
	{
		auto* Viewer = Cast<APlayerController>(GetOwner());
		if (const auto* Pawn = Cast<APawn>(GetOwner())) { Viewer = Pawn->GetController<APlayerController>(); }
		if (Viewer && Viewer->IsLocalController()) { Targets.Add(Viewer, EDreamSkillViewPolicy::Authored); }
	}
	const auto ActorsNow = LiveRoles();
	const auto& Action = *Request.Action();
	const auto& Spec = Action.Space;
	if (bPlayNative && Action.Effects.Num()) { Tracks = MakeShared<TArray<FDreamSkillEffect>>(Action.Effects); }
	for (const auto& Entry : Targets)
	{
		if (bSuppressed || Current != Request.Handle) { break; }
		if (!Entry.Key.IsValid() || Entry.Value == EDreamSkillViewPolicy::Off) { continue; }
		auto Playback = MakeShared<FDreamSkillViewer>();
		TSharedPtr<FDreamSkillSpacePlayer> Space;
		const auto Plan = FDreamSkillSpacePlayer::Evaluate(Spec, Entry.Value, 0, true, false);
		auto LocalPolicy = Plan.LocalPolicy;
		bool bNative = false;
		if (Plan.bRequested)
		{
			FPrewarm Warm;
			if (Prewarms.RemoveAndCopyValue(Entry.Key, Warm) && Warm.Slot == Request.Slot && Warm.Action == Action.Id && Warm.Policy == Entry.Value)
			{
				Space = Warm.Player;
			}
			const auto* Table = SpaceBindings.Find(Entry.Key);
			const auto* Input = Table ? Table->Find(Spec.Scene) : nullptr;
			const auto* Role = ActorsNow.Find(Spec.Role);
			if (!Role || !Input || !Input->Mesh.IsValid() || Input->Mesh->GetOwner() != *Role)
			{
				Input = nullptr;
				Space.Reset();
			}
			if (!Space)
			{
				Space = MakeShared<FDreamSkillSpacePlayer>();
				Space->Prepare(this, Entry.Key.Get(), Action, Input, Entry.Value, Stage);
			}
			if (Space->Status().bFallback)
			{
				LocalPolicy = Spec.Fallback == EDreamSkillSpaceFallback::Short ? EDreamSkillViewPolicy::Short : EDreamSkillViewPolicy::World;
			}
			else { bNative = IsValid(Stage); }
		}
		FString Problem;
		if (!Playback->Begin(Entry.Key.Get(), LocalPolicy, Request, Stage, GetOwner(), ActorsNow, Problem, bNative))
		{
			if (!Problem.IsEmpty()) { Failure = MoveTemp(Problem); }
			continue;
		}
		if (bSuppressed || Current != Request.Handle) { Playback->Stop(Request.Handle); break; }
		const bool bLow = Entry.Value == EDreamSkillViewPolicy::LowBudget || (Space && Space->Status().bLowBudget);
		TSharedPtr<FDreamSkillEffectPlayer> Effects;
		if (Tracks) { Effects = MakeShared<FDreamSkillEffectPlayer>(this, Entry.Key.Get(), Tracks.ToSharedRef(), bLow); }
		LocalViews.Add(FLocalPlayerView{Entry.Key, Playback, Space, Effects, bLow});
		if (Space) { Space->Attach(Request.Handle, Playback, Effects); }
	}
	if (Current == Request.Handle && !bSuppressed) { SampleEffects(0); }
	ClearPrewarms();
	UpdateSpaceTick();
}

void UDreamSkillPresentationComponent::BeginAction(const FDreamSkillRequest& Request)
{
	DSK_PROFILE_NAMED(Presentation, Request.Slot);
	Interrupt();
	Failure.Reset();
	LastSpaces.Reset();
	Current = Request.Handle;
	bFinishing = false;
	bSuppressed = !bEnabled || !GetOwner() || GetOwner()->GetNetMode() == NM_DedicatedServer;
	if (bSuppressed || !Request.Action() || !Bound.IsValid()) { ClearPrewarms(); return; }
	if (!Request.Action()->Space.bEnabled) { ClearPrewarms(); }
	InstallPreloads();
	ResolveRoles(*Request.Action());
	const FString Key = Request.Slot.ToString() + TEXT(".") + Current.ActionId.ToString();
	UDataAsset* Asset = Stages.FindRef(FName(*Key));
	if (!Request.Action()->CameraRig.bEnabled && !IsValid(Asset))
	{
		ClearPrewarms();
		if (!Request.Action()->Stage.IsEmpty()) { Failure = TEXT("Missing presentation: ") + Key; }
		return;
	}
	if (Request.Action()->View.bEnabled)
	{
		// A local view must never fall through to a director that selects a different player.
		BeginViews(Request, Asset);
		return;
	}
	if (Player.Start(GetOwner(), Current, Asset, LiveRoles(), Failure))
	{
		if (bSuppressed || Current != Request.Handle)
		{
			Player.Skip(Request.Handle);
			return;
		}
		bOwnsStage = true;
		Gather(*Asset);
		FireThrough(0);
	}
}

void UDreamSkillPresentationComponent::Gather(const UDataAsset& Asset)
{
#if DSK_WITH_STAGE
	const auto& Stage = CastChecked<UDreamStageAsset>(&Asset)->GetStage();
	for (const auto& Entry : Stage.Entries)
	{
		FTimed Item;
		switch (Entry.Verb)
		{
		case EDnaStageVerb::Spawn: Item.Cue.Kind = EDreamSkillCue::SpawnFX; break;
		case EDnaStageVerb::Sound: Item.Cue.Kind = EDreamSkillCue::Sound; break;
		case EDnaStageVerb::Shake: Item.Cue.Kind = EDreamSkillCue::Shake; break;
		case EDnaStageVerb::StopVfx: Item.Cue.Kind = EDreamSkillCue::StopFX; break;
		default: continue;
		}
		if (Entry.Asset.Len() >= NAME_SIZE) { Failure = TEXT("Overlong feedback key."); continue; }
		Item.AtMs = FMath::RoundToInt(Entry.Start * 1000.f);
		Item.Cue.Handle = Current;
		Item.Cue.Asset = FName(*Entry.Asset);
		Item.Cue.EventId = FGuid::NewGuid();
		Item.Cue.Amount = Entry.Verb == EDnaStageVerb::Spawn ? 1.f : Entry.Amount;
		Item.Cue.DurationMs = Entry.bRange ? FMath::Max(1, FMath::RoundToInt(Entry.End * 1000.f) - Item.AtMs) : 0;
		Item.Role = Entry.Target;
		Item.bPersistent = Entry.bFlag;
		Timeline.Add(MoveTemp(Item));
	}
#endif
}

void UDreamSkillPresentationComponent::FireThrough(int32 LocalMs)
{
	while (!bSuppressed && Player.IsPlaying() && Timeline.IsValidIndex(Cursor) && Timeline[Cursor].AtMs <= LocalMs)
	{
		// Copy and consume before dispatch. A project listener can skip synchronously.
		FTimed Item = Timeline[Cursor++];
		Release(Item.AtMs, Item.Cue.Kind == EDreamSkillCue::StopFX);
		USceneComponent* Anchor = nullptr;
		if (!Locate(Item.Role, Item.Cue, Anchor))
		{
			Failure = TEXT("Unbound presentation role or socket: ") + Item.Role.ToString();
			continue;
		}
		const int32 End = Item.Cue.DurationMs ? Item.AtMs + Item.Cue.DurationMs : INDEX_NONE;
		Emit(Item.Cue, Anchor, Item.bPersistent, End);
	}
	Release(LocalMs);
}

void UDreamSkillPresentationComponent::Sample(const FDreamSkillActionHandle& Handle, int32 LocalMs)
{
	DSK_PROFILE_NAMED(Presentation, Handle.ActionId);
	if (Handle != Current || bSuppressed || bFinishing) { return; }
	if (bLocalOnly)
	{
		// Camera callbacks may synchronously skip or detach the presentation.
		const auto Views = LocalViews;
		for (const auto& Entry : Views)
		{
			if (Current != Handle || bSuppressed) { break; }
			if (Entry.Playback->IsPlaying() && !Entry.Playback->Advance(Handle, LocalMs))
			{
				Failure = TEXT("Local camera binding lost or superseded.");
			}
			if (Entry.Space) { Entry.Space->Sample(Handle, LocalMs); }
		}
		if (Handle == Current && !bSuppressed) { SampleEffects(LocalMs); }
		return;
	}
	if (!bOwnsStage) { return; }
	if (!Player.IsPlaying())
	{
		// Another system replaced this director. Do not advance its new playback.
		bOwnsStage = false;
		Release(MAX_int32);
		return;
	}
	FireThrough(LocalMs);
	if (!bSuppressed) { Player.Advance(Handle, LocalMs); }
}

void UDreamSkillPresentationComponent::Notify(const FDreamSkillNotice& Notice)
{
	if (bSuppressed || bFinishing || Notice.Handle != Current || !Notice.Id.IsValid() || Delivered.Contains(Notice.Id)) { return; }
	Delivered.Add(Notice.Id);
	const auto ActorsNow = LiveRoles();
	for (int32 Index = 0; Index < Notice.Calls.Num(); ++Index)
	{
		FDreamSkillFeedback Cue;
		const FGuid Id = FGuid::NewDeterministicGuid(Notice.Id.ToString(), uint64(Index));
		if (FDreamSkillFeedbackSink::Parse(Notice.Calls[Index], Current, Id, Notice.HitPoint, ActorsNow, Cue)) { Emit(Cue); }
		if (bSuppressed || Current != Notice.Handle) { break; }
	}
}

void UDreamSkillPresentationComponent::NotifyInstant(const FDreamSkillNotice& Notice)
{
	DSK_PROFILE_SCOPE(Presentation);
	if (!bEnabled || !Bound.IsValid() || !Notice.Id.IsValid() || GetOwner()->GetNetMode() == NM_DedicatedServer) { return; }
	auto Local = LiveRoles();
	Local.Add(TEXT("Self"), GetOwner());
	Local.Add(TEXT("Hero"), GetOwner());
	for (int32 I = 0; I < Notice.Calls.Num() && bEnabled && Bound.IsValid(); ++I)
	{
		FDreamSkillFeedback Cue;
		const auto Id = FGuid::NewDeterministicGuid(Notice.Id.ToString(), uint64(I));
		if (!FDreamSkillFeedbackSink::Parse(Notice.Calls[I], Notice.Handle, Id, Notice.HitPoint, Local, Cue)) { continue; }
		if (bPlayNative && Cue.Kind != EDreamSkillCue::HitStop)
		{
			if (auto* Asset = ResolveCueAsset(Cue.Asset)) { FDreamSkillFeedbackSink::Play(GetOwner(), Cue, Asset); }
			else { ++Missing; }
		}
		OnCue.Broadcast(Cue);
	}
}

void UDreamSkillPresentationComponent::EndAction(const FDreamSkillActionHandle& Handle, bool bCompleted)
{
	if (Handle != Current || bFinishing) { return; }
	bFinishing = true;
	if (bCompleted && !bSuppressed && Player.Finish(Handle) && Player.IsRestoring())
	{
		SetComponentTickEnabled(bAutoTail);
		return;
	}
	Interrupt();
}

void UDreamSkillPresentationComponent::Interrupt()
{
	bSuppressed = true;
	bOwnsStage = false;
	bLocalOnly = false;
	ClearEffects();
	StopSpaces();
	auto Releasing = MoveTemp(LocalViews);
	const auto ReleasingHandle = Current;
	for (const auto& Entry : Releasing) { Entry.Playback->Stop(ReleasingHandle); }
	SetComponentTickEnabled(false);
	Player.Skip(Current);
	Release(MAX_int32);
	Timeline.Reset();
	Cursor = 0;
	Delivered.Reset();
	Roles.Reset();
	Sockets.Reset();
	Current = {};
}

bool UDreamSkillPresentationComponent::Skip(const FDreamSkillActionHandle& Handle)
{
	if (bSuppressed || Handle != Current || !Handle.ExecutionId.IsValid()) { return false; }
	Interrupt();
	return true;
}

void UDreamSkillPresentationComponent::SetEnabled(bool bInEnabled)
{
	const bool bWasEnabled = bEnabled;
	bEnabled = bInEnabled;
	if (!bEnabled) { ClearPrewarms(); Interrupt(); ClearPreloads(); }
	else if (!bWasEnabled) { QueueWarmups(); }
}

void UDreamSkillPresentationComponent::AdvanceTail(float Seconds)
{
	if (!bFinishing || bSuppressed) { return; }
	Player.AdvanceTail(Seconds);
	if (!Player.IsRestoring()) { Interrupt(); }
}

void UDreamSkillPresentationComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	DSK_PROFILE_SCOPE(Presentation);
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	PumpSpaces();
	if (bAutoTail) { AdvanceTail(DeltaTime); }
}

void UDreamSkillPresentationComponent::Detach()
{
	ClearPrewarms();
	Interrupt();
	SpaceActions.Reset();
	SpaceBindings.Reset();
	ClearPreloads();
	LastSpaces.Reset();
	Player.Reset();
	Bound.Reset();
	Mixes.Reset();
	ViewPolicies.Reset();
	Stages.Reset();
	DefaultRoles.Reset();
}

void UDreamSkillPresentationComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	Detach();
	Super::EndPlay(Reason);
}

void UDreamSkillPresentationComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	Detach();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
