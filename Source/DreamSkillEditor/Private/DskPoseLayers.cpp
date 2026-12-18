// Copyright DreamMoon. All Rights Reserved.

#include "DskPoseLayers.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/AnimCurveTypes.h"
#include "Animation/AnimSequence.h"
#include "Animation/AttributesRuntime.h"
#include "AnimationRuntime.h"
#include "BonePose.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/MemStack.h"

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

	static bool ApplyPoseLayer(UPoseableMeshComponent& Body, const FDskPoseLayer& Input, float Phase, int32 Root)
	{
		FMemMark Mark(FMemStack::Get());
		const FBoneContainer& Bones = Body.RequiredBones;
		FDskPoseBuffer Sample(Bones);
		FAnimExtractContext Context(double(Phase) * Input.Sequence->GetPlayLength(), false, {}, Input.Layer.bLoop);
		Context.bExtractWithRootMotionProvider = false;
		Input.Sequence->GetAnimationPose(Sample.Data, Context);

		// Mesh-space rotation deltas need the parent chain. Evaluate the complete additive
		// result against this frame's base before selecting the local transforms to publish.
		TOptional<FDskPoseBuffer> Combined;
		if (Input.Layer.bAdditive)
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

	bool SamplePoseLayers(UPoseableMeshComponent& Body, int32 AtMs, TConstArrayView<FDskPoseLayer> Layers, FString& Error)
	{
		Error.Reset();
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
			UAnimSequence* Sequence = Input.Sequence;
			if (!IsValid(Sequence) || Sequence->GetSkeleton() != Mesh->GetSkeleton())
			{
				Fail(TEXT("请绑定同骨架的动画序列。"));
				continue;
			}
			const float Length = Sequence->GetPlayLength();
			if (!FMath::IsFinite(Length) || Length <= 0.f || !FMath::IsFinite(Sequence->RateScale) || FMath::IsNearlyZero(Sequence->RateScale))
			{
				Fail(TEXT("序列时长或播放速率无效。"));
				continue;
			}
			const float Phase = PoseLayerPhase(Layer, AtMs, Length, Sequence->RateScale);
			if (Phase < 0.f) { continue; }
			if (Sequence->IsValidAdditive() != Layer.bAdditive || (Sequence->GetAdditiveAnimType() != AAT_None) != Layer.bAdditive)
			{
				Fail(Layer.bAdditive ? TEXT("需要有效的叠加动画序列。") : TEXT("需要非叠加动画序列。"));
				continue;
			}
			const FName RootName = PoseBranchRoot(Input);
			const int32 Root = RootName.IsNone() ? INDEX_NONE : Ref.FindBoneIndex(RootName);
			if (!RootName.IsNone() && Root == INDEX_NONE)
			{
				Fail(TEXT("找不到遮罩根骨骼 ") + RootName.ToString());
				continue;
			}
			if (!ApplyPoseLayer(Body, Input, Phase, Root)) { Fail(TEXT("序列采样结果无效。")); }
		}
		Body.RefreshBoneTransforms();
		return Error.IsEmpty();
	}
}
