// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillDefinition.h"

class UAnimSequence;
class UPoseableMeshComponent;
class USkeletalMesh;

namespace UE::DreamSkill::Editor
{
	/** World is the mesh transform at Align. An optional non-additive base clip is sampled in place. */
	struct FDskPairSource
	{
		USkeletalMesh* Mesh = nullptr;
		UAnimSequence* Sequence = nullptr;
		FTransform World = FTransform::Identity;
	};

	struct FDskPairResult
	{
		/** World-space hand and contact frame. To includes the rest-pose grip orientation offset. */
		FTransform From, To;
		FVector HeroRoot, PartnerRoot, BeforeIK;
		float DistanceCm = 0, AngleDeg = 0, Weight = 0;
		bool bReachable = false;
	};

	/** Shared travel from Contact through Commit. Runtime motion owns this offset for both actors. */
	FVector PairEntryOffset(const FDreamSkillAction& Action, int32 AtMs, const FDskPairSource& A, const FDskPairSource& B);
	bool SamplePairPose(const FDreamSkillAction& Action, int32 AtMs, const FDskPairSource& A, const FDskPairSource& B,
		UPoseableMeshComponent& BodyA, UPoseableMeshComponent& BodyB, FDskPairResult& Result, FString& Error,
		int32 HeroMs = INDEX_NONE, int32 PartnerMs = INDEX_NONE);

	/** Borrowed references for immediate inspection. Empty Folder builds transient sequences only. */
	struct FDskPairBake
	{
		UAnimSequence* Initiator = nullptr;
		UAnimSequence* Receiver = nullptr;
		float PeakDistanceCm = 0, PeakAngleDeg = 0;
	};

	bool BakePairPose(const FDreamSkillAction& Action, const FDskPairSource& A, const FDskPairSource& B,
		const FString& Folder, FString& Summary, FString& Error, FDskPairBake* Out = nullptr);
}
