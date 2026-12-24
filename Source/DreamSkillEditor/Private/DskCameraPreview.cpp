// Copyright DreamMoon. All Rights Reserved.

#include "DskCameraPreview.h"
#include "DskWorkspace.h"
#include "Components/SkinnedMeshComponent.h"

#if DSK_WITH_STAGE
#include "DreamStagePose.h"
#endif

namespace UE::DreamSkill::Editor
{
#if DSK_WITH_STAGE
	namespace CameraPreview
	{
		using EVerb = EDnaStageVerb;

		FString Label(const FDnaStageData& Stage, const FDnaStageEntry& Entry)
		{
			switch (Entry.Verb)
			{
			case EVerb::BlendFromGame: return TEXT("接入镜头");
			case EVerb::BlendBack: return TEXT("返回原视角");
			case EVerb::Push: return FString::Printf(TEXT("推进 %g cm"), Entry.Amount);
			case EVerb::Shake: return TEXT("震屏 · ") + Entry.Asset;
			default: break;
			}
			const TCHAR* Verb = Entry.Verb == EVerb::Cut ? TEXT("切换") : Entry.Verb == EVerb::Whip ? TEXT("甩镜") : TEXT("过渡");
			const FDnaStageShot* Shot = Stage.FindShot(Entry.Target);
			FString Result = FString::Printf(TEXT("%s · %s"), Verb, *Entry.Target.ToString());
			if (Shot && Shot->Fov > 0.f) { Result += FString::Printf(TEXT(" %g°"), Shot->Fov); }
			return Result;
		}

		// The director normally delegates view takeover/return to a player controller (VTBlend_Cubic).
		// Recover the interval from authored time, including restores beyond the last action frame.
		float StageWeight(const FDnaStageData& Stage, const FDnaStageCameraPose& Camera, float Time)
		{
			const float Duration = Camera.bReturning ? Camera.BlendOut : Camera.BlendIn;
			if (Duration <= 0.f) { return Camera.bReturning ? 0.f : 1.f; }
			float Start = 0.f;
			bool bTaken = false;
			auto Visit = [&](const FDnaStageEntry& Entry, float At)
			{
				if (Entry.Track != EDnaStageTrack::Camera || ::DreamStage::IsDnaStageCue(Entry)) { return; }
				const bool bTaking = Entry.Verb != EVerb::BlendBack;
				if (bTaken != bTaking) { bTaken = bTaking; Start = At; }
			};
			for (const auto& Entry : Stage.Entries)
			{
				if (Entry.Start > Time) { break; }
				Visit(Entry, Entry.Start);
			}
			if (Time >= Stage.Duration)
			{
				for (const auto& Entry : Stage.Restore) { Visit(Entry, Stage.Duration); }
			}
			const float Progress = FMath::SmoothStep(0.f, Duration, Time - Start);
			return Camera.bReturning ? 1.f - Progress : Progress;
		}
	}
#endif

	void FDskCameraPreview::Configure(const FWorkspace& Document, FName State)
	{
		Load(Document.Set(), State, Document.FindAction(State));
	}

	void FDskCameraPreview::SetMeshToActor(const FTransform& Self, const FTransform& Target)
	{
		ResetActorFrames();
		auto Invertible = [](const FTransform& Frame)
		{
			return Frame.IsValid() && Frame.GetScale3D().GetAbsMin() > UE_SMALL_NUMBER;
		};
		if (Invertible(Self)) { SelfRelative = Self; }
		if (Invertible(Target)) { TargetRelative = Target; }
	}

	FTransform FDskCameraPreview::ActorFrame(const USkinnedMeshComponent* Body, bool bOpponent) const
	{
		if (!IsValid(Body)) { return FTransform::Identity; }
		const auto& Relative = bOpponent ? TargetRelative : SelfRelative;
		// MeshWorld = MeshRelative * ActorWorld. Reconstruct the owner from each live pose,
		// including the mannequin's yaw, without repositioning the preview or its sockets.
		const FTransform& World = Body->GetComponentTransform();
		return Relative ? Relative->GetRelativeTransformReverse(World) : World;
	}

	FName FDskCameraPreview::RoleSymbol(FName Role) const
	{
		const FName* Symbol = Roles.Find(Role);
		return Symbol ? *Symbol : Role;
	}

	void FDskCameraPreview::Load(const Compiler::FCompiledSet& Set, FName State, const FDreamSkillAction* Action)
	{
		Stage.Reset();
		ResetActorFrames();
		Events.Reset();
		Roles.Reset();
		bHasCamera = false;
		if (!Action) { return; }
		// CameraRig also consumes aliases when the optional DreamStage module is absent.
		Roles = Set.Roles;
		Roles.Append(Action->Roles);
#if DSK_WITH_STAGE
		Stage = Set.Stages.FindRef(State);
		if (!Stage || Stage->bLineRelative) { return; }
		auto Add = [&](const FDnaStageEntry& Entry, bool bRestore)
		{
			if (Entry.Track != EDnaStageTrack::Camera) { return; }
			const float Start = bRestore ? Stage->Duration : Entry.Start;
			const float Over = Entry.Verb == EDnaStageVerb::Whip ? ::DreamStage::DnaWhipSeconds : Entry.Over;
			auto& Marker = Events.AddDefaulted_GetRef();
			Marker.StartMs = FMath::RoundToInt(Start * 1000.f);
			Marker.EndMs = FMath::RoundToInt(FMath::Max(Entry.End, Start + Over) * 1000.f);
			Marker.Label = CameraPreview::Label(*Stage, Entry);
			Marker.SourceFile = Action->Stage;
			Marker.SourceLine = Entry.SourceLine;
			Marker.bRestore = bRestore;
			Marker.bCue = ::DreamStage::IsDnaStageCue(Entry);
			bHasCamera |= !bRestore && !Marker.bCue;
		};
		for (const auto& Entry : Stage->Entries) { Add(Entry, false); }

		// BindAction appends each inline presentation clip after the standalone stage in source order.
		// DreamStage then sorts by time. Recover the inline suffix without relying on unique timestamps.
		TArray<FDskCameraMarker*> ByLine;
		for (auto& Marker : Events) { ByLine.Add(&Marker); }
		ByLine.Sort([](const FDskCameraMarker& A, const FDskCameraMarker& B) { return A.SourceLine < B.SourceLine; });
		for (int32 I = Action->Clips.Num() - 1; I >= 0 && !ByLine.IsEmpty(); --I)
		{
			const auto& Clip = Action->Clips[I];
			if (Clip.Track != TEXT("camera")) { continue; }
			auto* Marker = ByLine.Pop();
			Marker->ClipId = Clip.StableId;
			if (const auto* Source = Set.ClipSources.Find(Clip.StableId))
			{
				Marker->SourceFile = Source->File;
				Marker->SourceLine = Source->Site.Line;
			}
		}
		for (const auto& Entry : Stage->Restore) { Add(Entry, true); }
#endif
	}

	TArray<FName> FDskCameraPreview::ShotNames() const
	{
		TArray<FName> Result;
#if DSK_WITH_STAGE
		if (Stage)
		{
			for (const auto& Shot : Stage->Shots) { Result.Add(Shot.Name); }
		}
#endif
		return Result;
	}

	bool FDskCameraPreview::Sample(const USkinnedMeshComponent* Body, int32 AtMs,
		const FMinimalViewInfo& Base, FMinimalViewInfo& Out, const USkinnedMeshComponent* Opponent) const
	{
		Out = Base;
#if DSK_WITH_STAGE
		if (!bHasCamera || !Stage || !IsValid(Body) || AtMs < 0) { return false; }
		// Match FDreamSkillViewer::CameraAt at hard-cut boundaries (including float rounding).
		const float Time = AtMs * .001f;
		const auto Camera = ::DreamStage::SampleDnaStage(*Stage, Time).Camera;
		if (!Camera.bActive) { return false; }

		// Resolve each live shot against the two preview bodies, without spawning gameplay actors.
		auto Resolve = [&](FName Name, bool bLook)
		{
			Name = RoleSymbol(Name);
			const bool bTarget = Name == TEXT("Target") || Name == TEXT("TargetOrSelf") || Name == TEXT("Focus") || Name == TEXT("Enemy");
			const bool bUseOpponent = bTarget && IsValid(Opponent);
			const auto* Subject = bUseOpponent ? Opponent : Body;
			FString Socket = Name.ToString();
			Socket.RemoveSpacesInline();
			if (Socket.RemoveFromStart(TEXT("Socket(Self,")) && Socket.RemoveFromEnd(TEXT(")")))
			{
				Name = FName(*Socket.TrimStartAndEnd());
			}
			if (Subject->GetSkinnedAsset() && !Name.IsNone() && Subject->DoesSocketExist(Name)) { return Subject->GetSocketTransform(Name); }
			FTransform Result = ActorFrame(Subject, bUseOpponent);
			// Unprofiled sets historically aim at visible bounds. A profiled LookAt uses the
			// same actor origin as DreamStage, even when the character crouches or jumps.
			if (bLook && !(bUseOpponent ? TargetRelative : SelfRelative).IsSet() && Subject->GetSkinnedAsset())
			{
				Result.SetLocation(Subject->GetBounds().Origin);
			}
			return Result;
		};
		FDnaStageData Placed;
		for (FName Name : {Camera.From, Camera.To})
		{
			if (Name.IsNone() || Placed.FindShot(Name)) { continue; }
			const auto* Shot = Stage->FindShot(Name);
			if (!Shot) { continue; }
			auto& View = Placed.Shots.Add_GetRef(*Shot);
			const FName Anchor = Shot->Anchor.IsNone() ? Shot->LookAt : Shot->Anchor;
			const FTransform Frame = Resolve(Anchor, false);
			View.Offset = Frame.TransformPosition(Shot->Offset);
			const FVector Target = Resolve(Shot->LookAt.IsNone() ? Anchor : Shot->LookAt, true).GetLocation();
			View.bHasRotation = true;
			View.Rotation = Shot->bHasRotation ? Frame.TransformRotation(Shot->Rotation.Quaternion()).Rotator()
				: (Target - View.Offset).IsNearlyZero() ? Base.Rotation : (Target - View.Offset).Rotation();
		}
		const FMinimalViewInfo View = ::DreamStage::EvaluateDnaStageView(Placed, Camera, Base, [](FName) -> AActor* { return nullptr; });
		const float Weight = CameraPreview::StageWeight(*Stage, Camera, Time);
		Out.Location = FMath::Lerp(Base.Location, View.Location, Weight);
		Out.Rotation = FQuat::Slerp(Base.Rotation.Quaternion(), View.Rotation.Quaternion(), Weight).Rotator();
		Out.FOV = FMath::Lerp(Base.FOV, View.FOV, Weight);
		return true;
#else
		return false;
#endif
	}
}
