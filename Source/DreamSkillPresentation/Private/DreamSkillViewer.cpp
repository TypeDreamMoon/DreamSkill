// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillViewer.h"
#include "DreamSkillStageShot.h"
#include "Camera/CameraActor.h"
#include "DreamSkillLocalView.h"
#include "DreamSkillCameraSampler.h"
#include "DreamSkillBackend.h"
#include "Camera/CameraTypes.h"
#include "Engine/DataAsset.h"
#include "GameFramework/PlayerController.h"

#if DSK_WITH_STAGE
#include "DreamStageAsset.h"
#include "DreamStagePose.h"
#endif

namespace UE::DreamSkill::Views
{
	static EDreamSkillViewMode Mode(const FDreamSkillViewSpec& Spec, EDreamSkillViewPolicy Policy)
	{
		if (Policy == EDreamSkillViewPolicy::Authored || Policy == EDreamSkillViewPolicy::Full || Policy == EDreamSkillViewPolicy::LowBudget) { return Spec.Mode; }
		return Policy == EDreamSkillViewPolicy::Override ? EDreamSkillViewMode::Override : EDreamSkillViewMode::World;
	}

	static int32 End(const FDreamSkillViewSpec& Spec, EDreamSkillViewPolicy Policy)
	{
		return Policy == EDreamSkillViewPolicy::Short ? Spec.EnterMs : Spec.RecoverMs;
	}
}

FDreamSkillViewSample FDreamSkillViewer::Evaluate(const FDreamSkillViewSpec& Spec, EDreamSkillViewPolicy Policy, int32 TimeMs)
{
	FDreamSkillViewSample Result;
	if (!Spec.bEnabled || (Policy == EDreamSkillViewPolicy::Off || Policy > EDreamSkillViewPolicy::LowBudget) || TimeMs < 0 ||
		TimeMs >= UE::DreamSkill::Views::End(Spec, Policy)) { return Result; }
	Result.bActive = true;
	Result.Mode = UE::DreamSkill::Views::Mode(Spec, Policy);
	Result.bBlockMove = Spec.bBlockMove;
	Result.bBlockLook = Spec.bBlockLook;
	Result.bHideHUD = Spec.bHideHUD;
	if (Result.Mode == EDreamSkillViewMode::Override && TimeMs >= Spec.EnterMs && TimeMs < Spec.ReturnMs)
	{
		const float Ramp = float(FMath::Min(TimeMs - Spec.EnterMs, Spec.ReturnMs - TimeMs));
		const float Alpha = Spec.FadeMs > 0 ? FMath::SmoothStep(0.f, float(Spec.FadeMs), Ramp) : 1.f;
		Result.Exposure = Spec.Exposure * Alpha;
	}
	return Result;
}

bool FDreamSkillViewer::Begin(APlayerController* Viewer, EDreamSkillViewPolicy Policy, const FDreamSkillRequest& Request,
	UDataAsset* StageAsset, AActor* Owner, const TMap<FName, AActor*>& Actors, FString& Error, bool bStageDirector)
{
	Error.Reset();
	const auto* Action = Request.Action();
	if (bStarting || IsPlaying() || !Action || !Action->View.bEnabled || (Policy == EDreamSkillViewPolicy::Off || Policy > EDreamSkillViewPolicy::LowBudget) ||
		!IsValid(Owner) || !IsValid(Viewer) || !Viewer->IsLocalController() || Viewer->GetWorld() != Owner->GetWorld() ||
		(!Action->CameraRig.bEnabled && !IsValid(StageAsset)) || !Action->View.Validate(Action->DurationMs, Error)) { return false; }
	TGuardValue<bool> Guard(bStarting, true);
	View.Reset();
	Director.Reset();
	Roles.Reset();
	LastMs = INDEX_NONE;
	Rig = Action->CameraRig;
	if (Rig.bEnabled && !Rig.Validate(Action->DurationMs, Error)) { return false; }
	Settings = Action->View;
	Settings.Mode = UE::DreamSkill::Views::Mode(Settings, Policy);
	EndMs = UE::DreamSkill::Views::End(Settings, Policy);
	if (EndMs <= 0) { return false; }
	Handle = Request.Handle;
	Origin = Owner;
	OriginalTarget = Viewer->GetViewTarget();
	Stage = StageAsset;
	for (const auto& Entry : Actors)
	{
		if (IsValid(Entry.Value) && Entry.Value->GetWorld() == Owner->GetWorld()) { Roles.Add(Entry.Key, Entry.Value); }
	}
	FMinimalViewInfo First;
	if (!CameraAt(0, First))
	{
		Error = TEXT("Missing local stage, view target or shot binding.");
		return false;
	}
	const auto Candidate = MakeShared<FDreamSkillLocalView>();
	View = Candidate;
	TFunction<ACameraActor*()> Start;
	TFunction<void()> Finish;
	if (bStageDirector && !Rig.bEnabled)
	{
		Director = MakeShared<FDreamSkillStageShot>();
		Start = [Source = Director, Viewer, StageAsset, Channels = Roles]()
		{
			return Source->Start(Viewer, StageAsset, Channels, true) ? Source->Camera() : nullptr;
		};
		Finish = [Source = Director]() { Source->Stop(); };
	}
	if (!Candidate->Begin(Viewer, Handle, Settings, Error, MoveTemp(Start), MoveTemp(Finish)) || Candidate != View)
	{
		Stop(Handle);
		return false;
	}
	// A replaced shot may have been the previous view target before the registry handed it back.
	OriginalTarget = Candidate->OriginalTarget();
	if (!CameraAt(0, First) || Candidate != View || !Candidate->Sample(Handle, 0, First) || Candidate != View)
	{
		Stop(Handle);
		Error = TEXT("Unable to apply the initial local camera.");
		return false;
	}
	LastMs = 0;
	return true;
}

bool FDreamSkillViewer::CameraAt(int32 TimeMs, FMinimalViewInfo& Out) const
{
	auto* Previous = OriginalTarget.Get();
	if (!Origin.IsValid() || !Previous || Previous->GetWorld() != Origin->GetWorld()) { return false; }
	FMinimalViewInfo Base;
	Previous->CalcCamera(0.f, Base);
	if (!Origin.IsValid()) { return false; }
	if (Rig.bEnabled)
	{
		auto ResolveFrame = [&](FName Name, FTransform& Frame)
		{
			const AActor* Subject = Roles.FindRef(Name).Get();
			if (!IsValid(Subject) || Subject->IsActorBeingDestroyed() || Subject->GetWorld() != Origin->GetWorld()) { return false; }
			Frame = Subject->GetActorTransform();
			return true;
		};
		FTransform Anchor, Target;
		if (!ResolveFrame(Rig.Anchor, Anchor) || (!Rig.LookAt.IsNone() && !ResolveFrame(Rig.LookAt, Target))) { return false; }
		Out = Base;
		return FDreamSkillCameraSampler::Sample(Rig, TimeMs, Anchor, Rig.LookAt.IsNone() ? nullptr : &Target, Out);
	}
#if DSK_WITH_STAGE
	const auto* Asset = Cast<UDreamStageAsset>(Stage.Get());
	if (!Asset) { return false; }
	const auto& Data = Asset->GetStage();
	if (Data.bLineRelative || !FMath::IsFinite(Data.Duration) || Data.Duration <= 0.f) { return false; }
	const float Time = TimeMs * .001f;
	const auto Pose = ::DreamStage::SampleDnaStage(Data, Time).Camera;
	if (!Pose.bActive) { Out = Base; return true; }
	bool bMissing = false;
	auto Resolve = [&](FName Name) -> AActor*
	{
		auto* Actor = Name.IsNone() ? Origin.Get() : Roles.FindRef(Name).Get();
		if (!IsValid(Actor) || Actor->GetWorld() != Origin->GetWorld()) { bMissing = true; return nullptr; }
		return Actor;
	};
	Out = ::DreamStage::EvaluateDnaStageView(Data, Pose, Base, Resolve);
	if (bMissing) { return false; }

	// The local camera is already installed. Reconstruct the authored blend on the action clock
	// without asking the player camera manager to advance another real-time transition.
	const float Duration = Pose.bReturning ? Pose.BlendOut : Pose.BlendIn;
	float Weight = 1.f;
	if (Duration > 0.f)
	{
		bool bTaken = false;
		float Start = 0.f;
		for (const auto& Entry : Data.Entries)
		{
			if (Entry.Start > Time) { break; }
			if (Entry.Track != EDnaStageTrack::Camera || ::DreamStage::IsDnaStageCue(Entry)) { continue; }
			const bool bTake = Entry.Verb != EDnaStageVerb::BlendBack;
			if (bTake != bTaken) { bTaken = bTake; Start = Entry.Start; }
		}
		const float Alpha = FMath::SmoothStep(0.f, Duration, Time - Start);
		Weight = Pose.bReturning ? 1.f - Alpha : Alpha;
	}
	else if (Pose.bReturning) { Weight = 0.f; }
	Out.Location = FMath::Lerp(Base.Location, Out.Location, Weight);
	Out.Rotation = FQuat::Slerp(Base.Rotation.Quaternion(), Out.Rotation.Quaternion(), Weight).Rotator();
	Out.FOV = FMath::Lerp(Base.FOV, Out.FOV, Weight);
	return !Out.Location.ContainsNaN() && !Out.Rotation.ContainsNaN() && FMath::IsFinite(Out.FOV);
#else
	return false;
#endif
}

bool FDreamSkillViewer::Advance(const FDreamSkillActionHandle& Expected, int32 LocalMs)
{
	if (Handle != Expected || !IsPlaying() || LocalMs < LastMs) { return false; }
	if (LocalMs == LastMs) { return true; }
	LastMs = LocalMs;
	if (LocalMs >= EndMs) { Stop(Expected); return true; }
	FMinimalViewInfo Camera;
	const auto Active = View;
	if ((!Director || Director->Advance(LocalMs)) && CameraAt(LocalMs, Camera) && Active == View && Active->Sample(Expected, LocalMs, Camera)) { return true; }
	Stop(Expected);
	return false;
}

void FDreamSkillViewer::Stop(const FDreamSkillActionHandle& Expected)
{
	if (View && Expected == Handle)
	{
		const auto Releasing = MoveTemp(View);
		Releasing->End(Expected);
	}
}

bool FDreamSkillViewer::IsPlaying() const
{
	return View && View->IsActive();
}

bool FDreamSkillViewer::HasDirector() const
{
	return IsPlaying() && (Rig.bEnabled || (Director && Director->Valid()));
}

bool FDreamSkillViewer::CurrentPOV(FMinimalViewInfo& Out) const
{
	if (!IsPlaying()) { return false; }
	auto* Camera = View->CameraActor();
	if (!IsValid(Camera)) { return false; }
	Camera->CalcCamera(0.f, Out);
	return IsPlaying();
}

void FDreamSkillViewer::Fallback(const FDreamSkillActionHandle& Expected, bool bShort)
{
	if (Handle != Expected || !IsPlaying()) { return; }
	if (bShort)
	{
		EndMs = Settings.EnterMs;
		if (LastMs >= EndMs) { Stop(Expected); return; }
	}
	Settings.Mode = EDreamSkillViewMode::World;
	const auto Active = View;
	Active->ClearExposure(Expected);
	FMinimalViewInfo Base;
	if (LastMs >= 0 && CameraAt(LastMs, Base) && Active == View) { Active->Sample(Expected, LastMs, Base); }
}
