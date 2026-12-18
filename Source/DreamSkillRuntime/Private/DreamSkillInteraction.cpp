// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillInteraction.h"
#include "DreamSkillComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"

namespace UE::DreamSkill::Interaction
{
	static const FName Markers[] = {TEXT("Start"), TEXT("Align"), TEXT("Contact"), TEXT("Commit"), TEXT("Release")};

	static AActor* ReadActor(const FDreamSkillRequest& Request, FName Name)
	{
		TArray<FDreamSkillRoleValue> Values;
		return Request.ReadRole(Name, Values) && Values.Num() == 1 ? Cast<AActor>(Values[0].Object.Get()) : nullptr;
	}

	static UAnimMontage* CurrentMontage(const FDreamSkillInteraction::FSide& Side)
	{
		auto* Montage = Side.Playing.Get();
		if (!Montage || !Side.Animator.IsValid()) { return nullptr; }
		auto* Instance = Side.Animator->GetActiveInstanceForMontage(Montage);
		return Instance && Instance->GetInstanceID() == Side.InstanceId ? Montage : nullptr;
	}
}

FDreamSkillInteraction::~FDreamSkillInteraction() { Finish(); }

bool FDreamSkillInteraction::Setup(FSide& Side, AActor* Actor, FName Pose, int32 Duration)
{
	auto* Endpoint = Actor->FindComponentByClass<UDreamSkillPairParticipant>();
	if (!IsValid(Endpoint) || !Endpoint->IsRegistered() || Endpoint->IsPaired()) { return false; }
	Side.Endpoint = Endpoint;
	if (auto* Pawn = Cast<APawn>(Actor))
	{
		Side.Controller = Pawn->GetController();
		Side.bPossessed = Side.Controller.IsValid();
	}
	if (auto* Character = Cast<ACharacter>(Actor)) { Side.Movement = Character->GetCharacterMovement(); }
	// A missing variant can fall back to the shared pose. An invalid configured asset is an error.
	auto* Clip = Endpoint->Clips.Find(FName(*(Pose.ToString() + TEXT(".") + Frame.Variant.ToString())));
	if (!Clip) { Clip = Endpoint->Clips.Find(Pose); }
	int32 End = Duration;
	if (Clip && Clip->Animation)
	{
		auto* Mesh = Actor->FindComponentByClass<USkeletalMeshComponent>();
		const auto Bone = Actor == Frame.Initiator.Get() ? Spec.FromBone : Spec.ToBone;
		auto* Asset = Clip->Animation.Get();
		if (!IsValid(Mesh) || !Mesh->GetSkeletalMeshAsset() || !IsValid(Mesh->GetAnimInstance()) ||
			Mesh->GetBoneIndex(Bone) == INDEX_NONE || !IsValid(Asset) || !Asset->GetSkeleton() ||
			Asset->GetSkeleton() != Mesh->GetSkeletalMeshAsset()->GetSkeleton() ||
			(!Asset->IsA<UAnimMontage>() && !Asset->IsA<UAnimSequence>()) || Clip->Slot.IsNone()) { return false; }
		Side.Source = Asset;
		Side.Animator = Mesh->GetAnimInstance();
		Side.bAnimation = true;
		Side.Slot = Clip->Slot;
		End = FMath::RoundToInt(Asset->GetPlayLength() * 1000.f);
	}
	else if (Endpoint->bRequireAnimation) { return false; }
	const bool bExplicitTimes = Clip && !Clip->SyncMs.IsEmpty();
	if (bExplicitTimes && Clip->SyncMs.Num() != 4) { return false; }
	for (int32 I = 1; I <= 4; ++I)
	{
		Side.Keys[I] = bExplicitTimes ? Clip->SyncMs[I - 1] : int32(int64(Times[I]) * End / Duration);
		if (Side.Keys[I] <= Side.Keys[I - 1] || (Side.bAnimation && Side.Keys[I] > End)) { return false; }
	}
	return true;
}

FName FDreamSkillInteraction::Prepare(const FDreamSkillRequest& Request)
{
	using namespace UE::DreamSkill::Interaction;
	const auto& Action = *Request.Action();
	Spec = Action.Pair;
	Frame.Handle = Request.Handle;
	Frame.Effect = Spec.Effect;
	Frame.InitiatorPose = Spec.InitiatorPose;
	Frame.ReceiverPose = Spec.ReceiverPose;
	Frame.Initiator = ReadActor(Request, Spec.Initiator);
	Frame.Receiver = ReadActor(Request, Spec.Receiver);
	for (int32 I = 1; I <= 4; ++I) { Times[I] = Action.Markers.FindRef(Markers[I]); }
	FString Error;
	if (!Frame.Initiator.IsValid() || !Frame.Receiver.IsValid() || Frame.Initiator == Frame.Receiver ||
		!Motion.Prepare(Frame.Initiator.Get(), Frame.Receiver.Get(), Spec, Error)) { return TEXT("PairAlignment"); }
	Frame.Variant = Motion.Variant;
	if (!Setup(Sides[0], Frame.Initiator.Get(), Spec.InitiatorPose, Action.DurationMs) ||
		!Setup(Sides[1], Frame.Receiver.Get(), Spec.ReceiverPose, Action.DurationMs)) { return TEXT("PairUnavailable"); }
	const auto* Registered = Sides[1].Endpoint->Effects.Find(Spec.Effect);
	if (!Registered || !Registered->Apply) { return TEXT("PairEffect"); }
	Rule = *Registered;
	return Eligible() && CheckActors(false) ? NAME_None : FName(TEXT("PairDenied"));
}

bool FDreamSkillInteraction::CheckActors(bool bJoined) const
{
	if (bStopRequested || !Frame.Initiator.IsValid() || !Frame.Receiver.IsValid()) { return false; }
	if (bJoined && (!Host.IsValid() || Host->Current() != Frame.Handle || Host->bResetRequested || Host->DeferredEnd.IsSet())) { return false; }
	for (const auto& Side : Sides)
	{
		auto* Endpoint = Side.Endpoint.Get();
		if (!Endpoint || !Endpoint->IsRegistered() || Endpoint->IsBeingDestroyed()) { return false; }
		auto* Owner = Endpoint->GetOwner();
		if (!IsValid(Owner) || !Owner->HasAuthority() || Owner->IsActorBeingDestroyed()) { return false; }
		if (bJoined ? Endpoint->Ticket != Frame.Handle : Endpoint->IsPaired()) { return false; }
		if (Side.bPossessed && (!Side.Controller.IsValid() || Side.Controller->GetPawn() != Owner)) { return false; }
		if (Side.bAnimation && (!Side.Source.IsValid() || !Side.Animator.IsValid())) { return false; }
	}
	return true;
}

bool FDreamSkillInteraction::Eligible() const
{
	for (const auto& Side : Sides)
	{
		if (!Side.Endpoint.IsValid()) { return false; }
		const auto Consent = Side.Endpoint->CanJoin;
		if (Consent && !Consent(Frame)) { return false; }
	}
	return !Rule.Eligible || Rule.Eligible(Frame);
}

bool FDreamSkillInteraction::Lock(FSide& Side)
{
	if (!Side.Endpoint.IsValid()) { return false; }
	Side.bLocked = true;
	if (auto* Controller = Side.Controller.Get()) { Controller->SetIgnoreMoveInput(true); }
	if (auto* Move = Side.Movement.Get())
	{
		Side.PreviousMode = uint8(Move->MovementMode);
		Side.CustomMode = Move->CustomMovementMode;
		Move->StopMovementImmediately();
		Move->DisableMovement();
	}
	if (!Side.bAnimation) { return true; }
	auto* Animator = Side.Animator.Get();
	if (!Animator || !Side.Source.IsValid()) { return false; }
	auto* Montage = Cast<UAnimMontage>(Side.Source.Get());
	if (Montage)
	{
		if (Animator->Montage_Play(Montage, 1.f, EMontagePlayReturnType::MontageLength, 0.f, false) <= 0) { return false; }
	}
	else
	{
		Montage = Animator->PlaySlotAnimationAsDynamicMontage(Side.Source.Get(), Side.Slot, 0.f, .08f);
	}
	if (!Montage || !Side.Animator.IsValid()) { return false; }
	auto* Instance = Animator->GetActiveInstanceForMontage(Montage);
	if (!Instance) { return false; }
	Side.Playing = Montage;
	Side.InstanceId = Instance->GetInstanceID();
	Animator->Montage_Pause(Montage);
	return true;
}

void FDreamSkillInteraction::Unlock(FSide& Side)
{
	if (!Side.bLocked) { return; }
	Side.bLocked = false;
	if (auto* Montage = UE::DreamSkill::Interaction::CurrentMontage(Side)) { Side.Animator->Montage_Stop(.08f, Montage); }
	if (auto* Controller = Side.Controller.Get()) { Controller->SetIgnoreMoveInput(false); }
	if (auto* Move = Side.Movement.Get(); Move && Move->MovementMode == MOVE_None)
	{
		Move->SetMovementMode(EMovementMode(Side.PreviousMode), Side.CustomMode);
	}
}

bool FDreamSkillInteraction::Begin(UDreamSkillComponent* InHost)
{
	Host = InHost;
	if (!CheckActors(false) || !Eligible() || !CheckActors(false)) { return false; }
	bStarted = true;
	for (auto& Side : Sides)
	{
		Side.Endpoint->Ticket = Frame.Handle;
		Side.Endpoint->Host = InHost;
	}
	for (auto& Side : Sides) { if (!Lock(Side) || !CheckActors(true)) { return false; } }
	for (auto& Side : Sides)
	{
		Side.bNotified = true;
		Side.Endpoint->OnControl.Broadcast(Frame, true);
		if (!CheckActors(true)) { return false; }
	}
	if (auto* Player = Cast<APlayerController>(Sides[0].Controller.Get()); Player && Player->IsLocalController() &&
		Player->GetNetMode() != NM_DedicatedServer)
	{
		auto* Shot = Sides[0].Endpoint->LocalShots.FindRef(Frame.Effect).Get();
		if (IsValid(Shot) && Shot->GetWorld() == Player->GetWorld() && Player->GetViewTarget() != Shot)
		{
			PriorView = Player->GetViewTarget();
			PairView = Shot;
			Player->SetViewTarget(Shot);
		}
	}
	FString Error;
	return Present(0, UE::DreamSkill::Interaction::Markers[0], Error);
}

void FDreamSkillInteraction::Finish()
{
	if (!IsLocked()) { return; }
	bReleased = true;
	if (auto* Player = Cast<APlayerController>(Sides[0].Controller.Get()); Player && PairView.IsValid() &&
		Player->GetViewTarget() == PairView.Get())
	{
		Player->SetViewTarget(PriorView.IsValid() ? PriorView.Get() : Frame.Initiator.Get());
	}
	for (int32 I = 1; I >= 0; --I)
	{
		auto& Side = Sides[I];
		Unlock(Side);
		if (auto* Endpoint = Side.Endpoint.Get(); Endpoint && Endpoint->Ticket == Frame.Handle)
		{
			Endpoint->Host.Reset();
			Endpoint->Ticket = {};
			if (Side.bNotified) { Endpoint->OnControl.Broadcast(Frame, false); }
		}
	}
}

int32 FDreamSkillInteraction::LocalPose(const FSide& Side, int32 TimeMs) const
{
	for (int32 I = 1; I <= 4; ++I)
	{
		if (TimeMs > Times[I]) { continue; }
		return Side.Keys[I - 1] + int32(int64(TimeMs - Times[I - 1]) * (Side.Keys[I] - Side.Keys[I - 1]) / (Times[I] - Times[I - 1]));
	}
	return Side.Keys[4];
}

bool FDreamSkillInteraction::Present(int32 TimeMs, FName Marker, FString& Error)
{
	if (!CheckActors(true)) { return false; }
	Frame.TimeMs = TimeMs;
	Frame.Marker = Marker;
	Frame.InitiatorMs = LocalPose(Sides[0], TimeMs);
	Frame.ReceiverMs = LocalPose(Sides[1], TimeMs);
	const float Align = FMath::Min(1.f, float(TimeMs) / Times[1]);
	const float Travel = Spec.TravelCm > 0 ? FMath::Clamp(float(TimeMs - Times[2]) / (Times[3] - Times[2]), 0.f, 1.f) : 0.f;
	if (!Motion.Apply(Align, Travel, Error) || !CheckActors(true)) { return false; }
	for (int32 I = 0; I < 2; ++I)
	{
		auto& Side = Sides[I];
		if (!Side.bAnimation) { continue; }
		auto* Montage = UE::DreamSkill::Interaction::CurrentMontage(Side);
		if (!Montage) { return false; }
		Side.Animator->Montage_SetPosition(Montage, (I == 0 ? Frame.InitiatorMs : Frame.ReceiverMs) * .001f);
	}
	if (Marker == TEXT("Commit"))
	{
		if (Frame.bCommitted || !Eligible() || !CheckActors(true)) { return false; }
		Frame.bCommitted = true;
		Frame.Outcome = Rule.Apply(Frame);
		if (Frame.Outcome.IsNone() || !CheckActors(true)) { return false; }
	}
	for (const auto& Side : Sides)
	{
		Side.Endpoint->OnSample.Broadcast(Frame);
		if (!CheckActors(true)) { return false; }
	}
	return true;
}

bool FDreamSkillInteraction::Step(int32 LocalMs, FString& Error)
{
	if (!IsLocked() || LocalMs == Frame.TimeMs) { return true; }
	if (LocalMs < Frame.TimeMs) { return false; }
	// Advance to the exact contacts before the requested sample, even over an entire long frame.
	while (NextMarker <= 4 && Times[NextMarker] <= LocalMs)
	{
		const int32 I = NextMarker++;
		if (!Present(Times[I], UE::DreamSkill::Interaction::Markers[I], Error)) { return false; }
		if (I == 4) { Finish(); return true; }
	}
	return Frame.TimeMs == LocalMs || Present(LocalMs, NAME_None, Error);
}
