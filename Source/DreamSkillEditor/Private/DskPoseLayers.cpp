// Copyright DreamMoon. All Rights Reserved.

#include "DskPoseLayers.h"
#include "DreamSkillMontageBuilder.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/AnimCompositeBase.h"
#include "Animation/AnimCurveTypes.h"
#include "Animation/AnimSequence.h"
#include "Animation/AttributesRuntime.h"
#include "AnimationRuntime.h"
#include "BonePose.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/MemStack.h"
#include <cmath>

namespace UE::DreamSkill::Editor
{
	float PoseLayerPhase(const FDreamSkillAnimLayer& Layer, int32 AtMs, float LengthSeconds, float RateScale)
	{
		if (Layer.StartMs < 0 || AtMs < Layer.StartMs || AtMs >= Layer.EndMs ||
			!FMath::IsFinite(LengthSeconds) || LengthSeconds <= 0.f ||
			!FMath::IsFinite(RateScale) || FMath::IsNearlyZero(RateScale))
		{
			return -1.f;
		}

		const int32 Elapsed = AtMs - Layer.StartMs;
		float Phase;
		// Invert the runtime master's action clock. A looping master counts native cycles.
		if (Layer.Sync == EDreamSkillSync::Normalized || (Layer.Sync == EDreamSkillSync::Master && !Layer.bLoop))
		{
			Phase = float(Elapsed) / (Layer.EndMs - Layer.StartMs);
		}
		else
		{
			const float Seconds = (Elapsed / 1000.f) * FMath::Abs(RateScale);
			if (!Layer.bLoop && Seconds >= LengthSeconds) { return -1.f; }
			Phase = FMath::Fmod(Seconds, LengthSeconds) / LengthSeconds;
		}
		return RateScale < 0.f ? 1.f - Phase : Phase;
	}

	static FName PoseBranchRoot(const FDskPoseLayer& Input)
	{
		if (!Input.Root.IsNone()) { return Input.Root; }
		const FName Mask = Input.Layer.Mask.IsNone() ? Input.Layer.Channel : Input.Layer.Mask;
		if (Mask.IsNone() || Mask == TEXT("All") || Mask == TEXT("Body") || Mask == TEXT("FullBody")) { return NAME_None; }
		if (Mask == TEXT("Spine") || Mask == TEXT("UpperBody")) { return TEXT("spine_01"); }
		if (Mask == TEXT("RightChain") || Mask == TEXT("RightArm")) { return TEXT("clavicle_r"); }
		if (Mask == TEXT("LeftChain") || Mask == TEXT("LeftArm")) { return TEXT("clavicle_l"); }
		if (Mask == TEXT("FaceOnly") || Mask == TEXT("Face")) { return TEXT("neck_01"); }
		return Mask;
	}

	struct FDskPoseBuffer
	{
		FCompactPose Pose;
		FBlendedCurve Curve;
		UE::Anim::FStackAttributeContainer Attributes;
		FAnimationPoseData Data{ Pose, Curve, Attributes };

		explicit FDskPoseBuffer(const FBoneContainer& Bones)
		{
			Pose.SetBoneContainer(&Bones);
			Curve.InitFrom(Bones);
		}
	};

	struct FDskSequenceSample
	{
		UAnimSequence* Sequence = nullptr;
		double Seconds = 0.0;
		bool bLooping = false;
	};

	// A valid independent clip can finish before the action. In that case leave Out empty.
	static bool ResolvePoseSample(const FDskPoseLayer& Input, USkeleton* Skeleton, int32 AtMs,
		FDskSequenceSample& Out, FString& Error)
	{
		const FDreamSkillAnimLayer& Layer = Input.Layer;
		if (Input.Montage)
		{
			if (Input.Sequence)
			{
				Error = TEXT("同一动画层不能同时绑定序列和蒙太奇。");
				return false;
			}
			FDreamSkillBoundLayer Bound;
			if (!FDreamSkillMontageBuilder::Build(Layer, Input.Montage, Skeleton, Bound, Error)) { return false; }
			const float Span = Bound.EndSeconds - Bound.StartSeconds;
			// Looping master time already measures the unwrapped montage position in ms.
			const float Rate = Layer.Sync == EDreamSkillSync::Independent ? Input.Montage->RateScale : 1.f;
			const float Phase = PoseLayerPhase(Layer, AtMs, Span, Rate);
			if (Phase < 0.f) { return true; }
			// Float rounding must not select the first segment of the following section.
			const float Position = FMath::Min(Bound.StartSeconds + Phase * Span, std::nextafter(Bound.EndSeconds, Bound.StartSeconds));
			const FAnimTrack* Track = Input.Montage->GetAnimationData(Layer.Slot);
			const FAnimSegment* Segment = Track ? Track->GetSegmentAtTime(Position) : nullptr;
			float Seconds = 0.f;
			// UE resolves shared segment boundaries, trim, reverse rate and loops here.
			auto* Sequence = Segment ? Cast<UAnimSequence>(Segment->GetAnimationData(Position, Seconds)) : nullptr;
			if (!IsValid(Sequence) || !FMath::IsFinite(Seconds))
			{
				Error = FString::Printf(TEXT("插槽 %s 在 %.3f 秒没有可采样的序列。"), *Layer.Slot.ToString(), Position);
				return false;
			}
			Out = { Sequence, FMath::Clamp(Seconds, 0.f, Sequence->GetPlayLength()), Segment->LoopingCount > 1 };
			return true;
		}

		UAnimSequence* Sequence = Input.Sequence;
		if (!IsValid(Sequence) || Sequence->GetSkeleton() != Skeleton)
		{
			Error = TEXT("请绑定同骨架的动画序列或蒙太奇。");
			return false;
		}
		if (!Layer.Section.IsNone())
		{
			Error = TEXT("指定了段落，请绑定蒙太奇。");
			return false;
		}
		const float Length = Sequence->GetPlayLength();
		if (!FMath::IsFinite(Length) || Length <= 0.f || !FMath::IsFinite(Sequence->RateScale) || FMath::IsNearlyZero(Sequence->RateScale))
		{
			Error = TEXT("序列时长或播放速率无效。");
			return false;
		}
		const float Phase = PoseLayerPhase(Layer, AtMs, Length, Sequence->RateScale);
		if (Phase < 0.f) { return true; }
		if (Sequence->IsValidAdditive() != Layer.bAdditive || (Sequence->GetAdditiveAnimType() != AAT_None) != Layer.bAdditive)
		{
			Error = Layer.bAdditive ? TEXT("需要有效的叠加动画序列。") : TEXT("需要非叠加动画序列。");
			return false;
		}
		Out = { Sequence, double(Phase) * Length, Layer.bLoop };
		return true;
	}

	static bool ApplyPoseLayer(UPoseableMeshComponent& Body, const FDskSequenceSample& Input, int32 Root)
	{
		FMemMark Mark(FMemStack::Get());
		const FBoneContainer& Bones = Body.RequiredBones;
		FDskPoseBuffer Sample(Bones);
		FAnimExtractContext Context(Input.Seconds, false, {}, Input.bLooping);
		Context.bExtractWithRootMotionProvider = false;
		Input.Sequence->GetAnimationPose(Sample.Data, Context);

		// Mesh-space rotation deltas need the parent chain. Evaluate the complete additive
		// result against this frame's base before selecting the local transforms to publish.
		TOptional<FDskPoseBuffer> Combined;
		if (Input.Sequence->IsValidAdditive())
		{
			Combined.Emplace(Bones);
			Combined->Pose.CopyBonesFrom(Body.BoneSpaceTransforms);
			FAnimationRuntime::AccumulateAdditivePose(Combined->Data, Sample.Data, 1.f, Input.Sequence->GetAdditiveAnimType());
		}
		const FCompactPose& Result = Combined ? Combined->Pose : Sample.Pose;
		if (Result.ContainsNaN() || !Result.IsNormalized()) { return false; }
		for (FCompactPoseBoneIndex Index : Result.ForEachBoneIndex())
		{
			const int32 Bone = Bones.MakeMeshPoseIndex(Index).GetInt();
			if (Root == INDEX_NONE || Bone == Root || Bones.GetReferenceSkeleton().BoneIsChildOf(Bone, Root))
			{
				Body.BoneSpaceTransforms[Bone] = Result[Index];
			}
		}
		return true;
	}

	bool SamplePoseLayers(UPoseableMeshComponent& Body, int32 AtMs, TConstArrayView<FDskPoseLayer> Layers,
		FString& Error, int32* OutActiveLayers)
	{
		Error.Reset();
		if (OutActiveLayers) { *OutActiveLayers = 0; }
		USkeletalMesh* Mesh = Cast<USkeletalMesh>(Body.GetSkinnedAsset());
		if (!IsValid(Mesh) || !Mesh->GetSkeleton() || !Mesh->GetRefSkeleton().GetNum())
		{
			Error = TEXT("请选择带骨架的骨骼网格。");
			return false;
		}

		// PoseableMesh only reinitializes RequiredBones on a bone count change. A different
		// mesh with the same count can still have a different mapping to the skeleton.
		const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
		const FBoneContainer& Bones = Body.RequiredBones;
		if (!Bones.IsValid() || Bones.GetSkeletalMeshAsset() != Mesh || Bones.GetSkeletonAsset() != Mesh->GetSkeleton()
			|| Bones.GetCompactPoseNumBones() != Ref.GetNum() || Body.GetNumComponentSpaceTransforms() != Ref.GetNum())
		{
			Body.BoneSpaceTransforms.Reset();
			if (!Body.AllocateTransformData())
			{
				Error = TEXT("无法初始化预览骨骼。");
				return false;
			}
		}
		Body.BoneSpaceTransforms = Ref.GetRefBonePose();
		for (const FDskPoseLayer& Input : Layers)
		{
			const FDreamSkillAnimLayer& Layer = Input.Layer;
			if (AtMs < Layer.StartMs || AtMs >= Layer.EndMs) { continue; }
			auto Fail = [&](const FString& Reason)
			{
				if (Error.IsEmpty()) { Error = Layer.Channel.ToString() + TEXT(" · ") + Reason; }
			};
			FDskSequenceSample Sample;
			FString Reason;
			if (!ResolvePoseSample(Input, Mesh->GetSkeleton(), AtMs, Sample, Reason))
			{
				Fail(Reason);
				continue;
			}
			if (!Sample.Sequence) { continue; }
			const FName RootName = PoseBranchRoot(Input);
			const int32 Root = RootName.IsNone() ? INDEX_NONE : Ref.FindBoneIndex(RootName);
			if (!RootName.IsNone() && Root == INDEX_NONE)
			{
				Fail(TEXT("找不到遮罩根骨骼 ") + RootName.ToString());
				continue;
			}
			if (!ApplyPoseLayer(Body, Sample, Root)) { Fail(TEXT("序列采样结果无效。")); }
			else
			{
				// A movement-driven host may play a transient first-frame-locked copy of the
				// same sequence. Keep the preview and sparring bake aligned without mutating it.
				if (Input.bLockRootMotion && Sample.Sequence->HasRootMotion() && !Layer.bAdditive &&
					(Root == INDEX_NONE || Root == 0))
				{
					const FAnimExtractContext First(0., false, {}, false);
					Body.BoneSpaceTransforms[0] = Sample.Sequence->ExtractRootTrackTransform(First, &Bones);
				}
				if (OutActiveLayers) { ++*OutActiveLayers; }
			}
		}
		Body.RefreshBoneTransforms();
		return Error.IsEmpty();
	}
}
