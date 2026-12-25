// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSpacePlayer.h"
#include "DreamSkillProfiler.h"
#include "DreamSkillEffectPlayer.h"
#include "DreamSkillCameraSampler.h"
#include "DreamSkillRealm.h"
#include "DreamSkillStageShot.h"
#include "Misc/ScopeExit.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DataAsset.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"

FDreamSkillSpaceSample FDreamSkillSpacePlayer::Evaluate(const FDreamSkillSpaceSpec& Spec, EDreamSkillViewPolicy Policy,
	int32 TimeMs, bool bReady, bool bSkipped)
{
	using P = EDreamSkillViewPolicy;
	FDreamSkillSpaceSample Result;
	Result.bSkipped = bSkipped;
	Result.LocalPolicy = bSkipped ? P::Off : Policy;
	if (TimeMs < 0 || bSkipped || !Spec.bEnabled || (Policy != P::Authored && Policy != P::Full && Policy != P::LowBudget)) { return Result; }
	Result.bRequested = true;
	Result.Size = Policy == P::LowBudget ? Spec.BudgetSize : Spec.Size;
	Result.bInside = bReady && TimeMs >= Spec.EnterMs && TimeMs < Spec.ReturnMs;
	Result.bFallback = !bReady && TimeMs >= Spec.EnterMs;
	Result.LocalPolicy = Result.bFallback
		? (Spec.Fallback == EDreamSkillSpaceFallback::Short ? P::Short : P::World) : P::Override;
	return Result;
}

struct FDreamSkillSpaceRun
{
	FDreamSkillRealm Realm;
	TSharedPtr<FDreamSkillEffectPlayer> Effects;
	FDreamSkillStageShot Shot;
	FDreamSkillSpaceBinding Binding;
	FDreamSkillSpaceSpec Spec;
	FDreamSkillCameraRig Rig;
	TWeakObjectPtr<UDataAsset> Asset;
	TWeakObjectPtr<UStaticMeshComponent> AttachedProp;
	TWeakObjectPtr<APlayerController> Viewer;
	TWeakPtr<FDreamSkillViewer> Host;
	FDreamSkillSpaceStatus Info;
	double Started = 0., MaxReadyMs = 0.;
	uint64 BudgetTicket = 0;
	uint64 LastTicket = 0;
	int32 At = 0, Presented = INDEX_NONE, BlendMs = 0;
	bool bBuilt = false, bBusy = false, bClosing = false;

	~FDreamSkillSpaceRun() { Close(); }

	void Stats()
	{
		const auto S = Realm.Snapshot();
		Info.Shows = S.Shows;
		Info.Hides = S.Hides;
		Info.Captures = S.Captures;
		Info.Advances = S.Advances;
		Info.bShown = S.bShown;
		Info.Bytes = S.Views > 0 && S.Captures > 0 && !Info.bReleased ? int64(Info.Size.X) * Info.Size.Y * 4 : 0;
		Info.PeakBytes = FMath::Max(Info.PeakBytes, Info.Bytes);
	}

	void Close()
	{
		if (Info.bReleased) { return; }
		bClosing = true;
		if (bBusy) { return; }
		Info.bReleased = true;
		if (Effects) { Effects->LeaveRealm(); }
		Realm.Hide();
		Shot.Stop();
		Realm.Release();
		if (Binding.Budget && BudgetTicket)
		{
			Binding.Budget->Release(BudgetTicket);
			BudgetTicket = 0;
			Info.ReservedBytes = 0;
		}
		Stats();
		Info.bShown = Info.bReady = false;
	}

	void Fallback(const FString& Reason)
	{
		if (bClosing) { return; }
		Info.bFallback = true;
		Info.Reason = Reason.IsEmpty() ? TEXT("Space unavailable") : Reason;
		if (const auto Local = Host.Pin()) { Local->Fallback(Info.Handle, Spec.Fallback == EDreamSkillSpaceFallback::Short); }
		Close();
	}

	bool Build()
	{
		auto* World = Realm.World();
		auto* Proxy = Realm.Proxy();
		if (!World || !Proxy || !Binding.Mesh.IsValid() || Proxy->GetWorld() != World ||
			World == Binding.Mesh->GetWorld()) { return false; }
		// Pin the replica before project scenery can add more static meshes.
		if (Binding.Weapon.IsValid()) { AttachedProp = Proxy->FindComponentByClass<UStaticMeshComponent>(); }
		if (Binding.BuildScene && !Binding.BuildScene(*World, *Proxy)) { return false; }
		if (bClosing || !Realm.Follow()) { return false; }
		if (!Rig.bEnabled)
		{
			TMap<FName, TWeakObjectPtr<AActor>> Roles;
			Roles.Add(Spec.Role, Proxy);
			Roles.Add(TEXT("Self"), Proxy);
			if (!Shot.Start(Proxy, Asset.Get(), Roles, false)) { return false; }
		}
		Info.bRealmDirector = Rig.bEnabled || Shot.Valid();
		bBuilt = true;
		return true;
	}

	// Hybrid matches both endpoints in host space. Isolated uses the authored pose and POV unchanged.
	float StageWeight(int32 Ms) const
	{
		if (Spec.Mode == EDreamSkillSpaceMode::Isolated || !BlendMs) { return 1.f; }
		const float Distance = float(FMath::Min(Ms - Spec.EnterMs, Spec.ReturnMs - Ms));
		return FMath::SmoothStep(0.f, float(BlendMs), Distance);
	}

	bool DrivePose(int32 Ms, bool bMatch)
	{
		auto* Source = Binding.Mesh.Get();
		if (!Source || !Realm.Proxy() || Binding.Weapon.IsStale()) { return false; }
		TArray<FTransform> Bones = Source->GetBoneSpaceTransforms();
		if (!bMatch && Binding.Pose)
		{
			auto StagePose = Bones;
			if (!Binding.Pose(Ms, StagePose) || StagePose.Num() != Bones.Num()) { return false; }
			const float Weight = StageWeight(Ms);
			for (int32 I = 0; I < Bones.Num(); ++I)
			{
				const auto HostPose = Bones[I];
				Bones[I].Blend(HostPose, StagePose[I], Weight);
			}
		}
		if (bClosing || !Binding.Mesh.IsValid() ||
			!Realm.SetStagePose(Source->GetComponentTransform() * Binding.SourceToRealm, Bones)) { return false; }
		// Follow() is no longer allowed after director takeover. Socket offsets can
		// still change independently of the hand bones, including on the return frame.
		if (auto* Weapon = Binding.Weapon.Get())
		{
			auto* Proxy = Realm.Proxy();
			auto* Replica = AttachedProp.Get();
			if (!Proxy || !Replica || Replica->GetAttachParent() != Proxy->GetRootComponent() ||
				Replica->GetAttachSocketName() != Weapon->GetAttachSocketName()) { return false; }
			Replica->SetRelativeTransform(Weapon->GetRelativeTransform());
		}
		return !bClosing;
	}

	bool Camera(int32 Ms, FMinimalViewInfo& Out)
	{
		auto* Proxy = Realm.Proxy();
		if (!Proxy) { return false; }
		const auto Local = Host.Pin();
		if (Local)
		{
			FMinimalViewInfo Base;
			if (!Local->CurrentPOV(Base) || !Realm.MatchCamera(Base, Out)) { return false; }
		}
		const auto Matched = Out;
		if (Binding.UpdateScene)
		{
			Binding.UpdateScene(*Proxy, Ms);
			if (bClosing || Realm.Proxy() != Proxy || !Binding.Mesh.IsValid()) { return false; }
		}
		if (Rig.bEnabled)
		{
			const auto Frame = Proxy->GetActorTransform();
			if (!FDreamSkillCameraSampler::Sample(Rig, Ms, Frame, Rig.LookAt.IsNone() ? nullptr : &Frame, Out)) { return false; }
		}
		else if (!Shot.Advance(Ms) || !Shot.Sample(Asset.Get(), Out)) { return false; }
		if (Binding.bAnchorToOwner && !Rig.bEnabled)
		{
			const auto* Mesh = Binding.Mesh.Get();
			const auto* Owner = Mesh ? Mesh->GetOwner() : nullptr;
			if (!IsValid(Owner)) { return false; }
			const FTransform Frame = Owner->GetActorTransform() * Binding.SourceToRealm;
			const FTransform& Imported = Proxy->GetActorTransform();
			Out.Location = Frame.TransformPosition(Imported.InverseTransformPosition(Out.Location));
			Out.Rotation = Frame.TransformRotation(Imported.InverseTransformRotation(Out.Rotation.Quaternion())).Rotator();
		}
		if (Local && Spec.Mode == EDreamSkillSpaceMode::Hybrid)
		{
			const float Weight = StageWeight(Ms);
			Out.Location = FMath::Lerp(Matched.Location, Out.Location, Weight);
			Out.Rotation = FQuat::Slerp(Matched.Rotation.Quaternion(), Out.Rotation.Quaternion(), Weight).Rotator();
			Out.FOV = FMath::Lerp(Matched.FOV, Out.FOV, Weight);
		}
		if (Binding.Grade) { Binding.Grade(Ms, Out); }
		return !bClosing;
	}

	void Miss(const TCHAR* Reason)
	{
		if (bClosing || Info.bTimedOut) { return; }
		Info.bTimedOut = true;
		Info.BudgetReason = TEXT("FirstFrameDeadline");
		if (Binding.Budget) { Binding.Budget->RecordReady(BudgetTicket, true); }
		Fallback(Reason);
	}

	bool Expired()
	{
		if (!Info.bReady && MaxReadyMs > 0. && (FPlatformTime::Seconds() - Started) * 1000. >= MaxReadyMs)
		{
			Miss(TEXT("Presentation exceeded its wall-clock warmup budget"));
			return true;
		}
		return false;
	}

	void Warm()
	{
		if (Info.bReady || !Realm.WorldReady()) { return; }
		if (!bBuilt && !Build()) { Fallback(TEXT("Scene, visual proxy or director failed")); return; }
		if (bClosing || Expired()) { return; }
		uint64 Ticket = 0;
		if (auto* Image = Realm.Candidate(Ticket); Image && Ticket && Ticket != LastTicket)
		{
			LastTicket = Ticket;
			auto* Proxy = Realm.Proxy();
			if (!Proxy) { Fallback(TEXT("Lost proxy")); return; }
			const bool bAccepted = Binding.AcceptFrame && Binding.AcceptFrame(*Image, *Proxy);
			if (bClosing || Expired()) { return; }
			if (bAccepted && Realm.Confirm(Ticket))
			{
				if (bClosing || Expired()) { return; }
				if (Binding.Budget) { Binding.Budget->RecordReady(BudgetTicket, false); }
				Info.bReady = true;
				Info.Serial = Ticket;
				Info.ReadyMs = (FPlatformTime::Seconds() - Started) * 1000.;
				return;
			}
			++Info.Rejected;
		}
		if (Realm.Snapshot().bPendingFrame || !Realm.Follow()) { return; }
		FMinimalViewInfo First;
		if (!Camera(Spec.EnterMs, First)) { Fallback(TEXT("No valid opening view")); return; }
		Realm.Advance(Spec.EnterMs);
		Realm.Capture(First);
	}

	void Return()
	{
		const auto Local = Host.Pin();
		FMinimalViewInfo Base, Mapped;
		if (Local && Local->CurrentPOV(Base) && DrivePose(Spec.ReturnMs, true) && Realm.MatchCamera(Base, Mapped))
		{
			const auto& Frame = Binding.SourceToRealm;
			Info.ReturnErrorCm = float(FVector::Distance(Base.Location, Frame.InverseTransformPosition(Mapped.Location)));
			Info.ReturnAngleDeg = float(FMath::RadiansToDegrees(Base.Rotation.Quaternion().AngularDistance(
				Frame.InverseTransformRotation(Mapped.Rotation.Quaternion()))));
			Info.ReturnFovError = FMath::Abs(Base.FOV - Mapped.FOV);
			auto* Proxy = Realm.Proxy();
			auto* Body = Proxy ? Cast<UPoseableMeshComponent>(Proxy->GetRootComponent()) : nullptr;
			auto* Source = Binding.Mesh.Get();
			if (Source && Body && Body->GetNumBones() == Source->GetNumBones())
			{
				const auto& A = Body->GetComponentSpaceTransforms();
				const auto& B = Source->GetComponentSpaceTransforms();
				if (A.Num() && A.Num() == B.Num())
				{
					for (int32 I = 0; I < B.Num(); ++I)
					{
						Info.BoneErrorCm = FMath::Max(Info.BoneErrorCm, float(FVector::Distance(A[I].GetLocation(), B[I].GetLocation())));
					}
					if (auto* Weapon = Binding.Weapon.Get())
					{
						auto* Replica = AttachedProp.Get();
						Info.WeaponErrorCm = Replica ? float(FVector::Distance(Weapon->GetComponentLocation(),
							Frame.InverseTransformPosition(Replica->GetComponentLocation()))) : MAX_flt;
					}
					Info.bMatched = Info.ReturnErrorCm < .5f && Info.ReturnAngleDeg < .5f && Info.ReturnFovError < .05f &&
						Info.BoneErrorCm < .5f && Info.WeaponErrorCm < .5f;
				}
			}
		}
		if (!Info.bMatched) { Info.Reason = TEXT("Return pose or camera could not be matched"); }
		Close();
	}

	void Tick()
	{
		if (bClosing || bBusy) { return; }
		DSK_PROFILE_NAMED(Realm, Info.Scene);
		bBusy = true;
		ON_SCOPE_EXIT
		{
			bBusy = false;
			if (bClosing) { Close(); }
			else if (Realm.Failed()) { Fallback(Realm.LastError()); }
			Stats();
		};
		if (!Viewer.IsValid() || !Binding.Mesh.IsValid() || Realm.Failed()) { Fallback(Realm.LastError()); return; }
		const auto Local = Host.Pin();
		const bool bPlaying = Info.Handle.ExecutionId.IsValid();
		if (bPlaying && (!Local || !Local->IsPlaying())) { Close(); return; }
		// Never wait at a cut or show a whole interval that a long frame has skipped.
		if (bPlaying && At >= Spec.ReturnMs)
		{
			if (Info.bTaken) { Return(); }
			else { Fallback(TEXT("Frame skipped the presentation interval")); }
			return;
		}
		if (!Info.bTaken)
		{
			if (Expired()) { return; }
			if (bPlaying && At > Spec.EnterMs && !Info.bReady)
			{
				// A candidate first observed after a dropped frame cannot prove readiness at the cut.
				Miss(TEXT("No confirmed frame before the entry deadline"));
				return;
			}
			Warm();
			if (!bPlaying || At < Spec.EnterMs || bClosing) { return; }
			if (!Info.bReady || !Realm.Ready()) { Miss(TEXT("First frame missed the entry deadline")); return; }
			if (!Realm.TakeOver()) { Fallback(TEXT("Proxy could not be taken over")); return; }
			Info.bTaken = true;
		}
		if (!Realm.WorldReady() || !Realm.Proxy() || (Info.bShown && !Realm.IsShown()))
		{
			Fallback(TEXT("Lost local space ownership"));
			return;
		}
		if (Presented == At) { return; }
		if (Realm.Snapshot().bQueued && Presented >= 0) { return; }
		FMinimalViewInfo POV;
		if (!DrivePose(At, false) || !Camera(At, POV))
		{
			Fallback(TEXT("Stage pose or view unavailable"));
			return;
		}
		if (Effects) { Effects->BeforeCapture(Realm.Proxy(), Realm.Output(), At, POV); }
		if (bClosing || !Realm.Proxy()) { return; }
		Realm.Advance(At);
		if (Realm.Capture(POV)) { Presented = At; }
		if (!Info.bShown)
		{
			if (!Realm.Show()) { Fallback(TEXT("Confirmed view could not be shown")); }
			else { Info.ShowAtMs = At; }
		}
	}
};

FDreamSkillSpacePlayer::~FDreamSkillSpacePlayer() { Stop(); }

bool FDreamSkillSpacePlayer::Prepare(UObject* Owner, APlayerController* PC, const FDreamSkillAction& Action,
	const FDreamSkillSpaceBinding* Binding, EDreamSkillViewPolicy Policy, UDataAsset* Asset)
{
	if (Run) { return false; }
	const auto S = MakeShared<FDreamSkillSpaceRun>();
	Run = S;
	const auto Request = Evaluate(Action.Space, Policy, 0, true, false);
	S->Spec = Action.Space;
	S->BlendMs = Action.View.FadeMs;
	S->Rig = Action.CameraRig;
	S->Asset = Asset;
	S->Viewer = PC;
	S->Info.Scene = S->Spec.Scene;
	S->Info.Size = Request.Size;
	S->Info.bRequested = Request.bRequested;
	S->Info.bLowBudget = Policy == EDreamSkillViewPolicy::LowBudget;
	S->Started = FPlatformTime::Seconds();
	if (!Request.bRequested || !Binding || !Binding->Mesh.IsValid() || !Binding->AcceptFrame ||
		!IsValid(Owner) || !IsValid(PC) || !FDreamSkillRealm::Available())
	{
		S->Fallback(TEXT("No approved binding or rendered DreamRealm backend"));
		return false;
	}
	S->Binding = *Binding;
	if (S->Binding.Budget)
	{
		const auto Grant = S->Binding.Budget->Reserve(PC->GetLocalPlayer(), S->Spec.Scene, S->Spec.Size,
			S->Spec.BudgetSize, S->Info.bLowBudget, S->Binding.SceneLimitBytes);
		S->BudgetTicket = Grant.Ticket;
		S->MaxReadyMs = Grant.MaxReadyMs;
		auto& Info = S->Info;
		Info.Size = Grant.Size;
		Info.ReservedBytes = Grant.Bytes;
		Info.BudgetLimitBytes = Grant.LimitBytes;
		Info.BudgetMs = Grant.FrameMs;
		Info.BudgetReason = Grant.Reason;
		Info.bLowBudget = Grant.bLow;
		Info.bUnderPressure = Grant.bPressure;
		Info.bBudgetDenied = Grant.Ticket == 0;
		if (!Grant.Ticket)
		{
			S->Fallback(TEXT("No space budget: ") + Grant.Reason.ToString());
			return false;
		}
	}
	FString Error;
	if (!S->Realm.Prepare(Owner, PC->GetLocalPlayer(), Binding->Mesh.Get(), Binding->Weapon.Get(), Binding->Map,
		Binding->SourceToRealm, S->Info.Size, Error))
	{
		S->Fallback(Error);
		return false;
	}
	return true;
}

bool FDreamSkillSpacePlayer::Attach(const FDreamSkillActionHandle& Handle, const TSharedPtr<FDreamSkillViewer>& Viewer,
	const TSharedPtr<FDreamSkillEffectPlayer>& Effects)
{
	const auto S = Run;
	if (!S || S->Info.Handle.ExecutionId.IsValid() || !Viewer || !Handle.ExecutionId.IsValid()) { return false; }
	S->Host = Viewer;
	S->Effects = Effects;
	S->Info.Handle = Handle;
	S->Info.bHostDirector = Viewer->HasDirector();
	S->Tick();
	return !S->bClosing;
}

void FDreamSkillSpacePlayer::Pump()
{
	if (const auto S = Run) { S->Tick(); }
}

void FDreamSkillSpacePlayer::Sample(const FDreamSkillActionHandle& Handle, int32 LocalMs)
{
	const auto S = Run;
	if (!S || S->Info.Handle != Handle || LocalMs < S->At) { return; }
	S->At = LocalMs;
	S->Tick();
}

void FDreamSkillSpacePlayer::Stop()
{
	if (const auto S = Run) { S->Close(); }
}

FDreamSkillSpaceStatus FDreamSkillSpacePlayer::Status() const
{
	return Run ? Run->Info : FDreamSkillSpaceStatus{};
}

UTextureRenderTarget2D* FDreamSkillSpacePlayer::Output() const
{
	return Run ? Run->Realm.Output() : nullptr;
}
