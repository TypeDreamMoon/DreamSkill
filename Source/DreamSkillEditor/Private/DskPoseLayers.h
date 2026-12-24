// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillAnimationTypes.h"

class UAnimSequence;
class UPoseableMeshComponent;

namespace UE::DreamSkill::Editor
{
	/** Borrow one sequence or montage for this sample. Root overrides the plan mask with a mesh bone. */
	struct FDskPoseLayer
	{
		FDreamSkillAnimLayer Layer;
		UAnimSequence* Sequence = nullptr;
		FName Root;
		UAnimMontage* Montage = nullptr;
		bool bLockRootMotion = false;
	};

	/** Sequence phase at an absolute action time, or -1 outside the live interval. */
	float PoseLayerPhase(const FDreamSkillAnimLayer& Layer, int32 AtMs, float LengthSeconds, float RateScale = 1.f);

	/**
	 * Rebuild the local pose from reference in input order, base first. An empty view resets
	 * the mesh. Invalid active layers are skipped and the first diagnostic is returned.
	 * OutActiveLayers counts only layers that contributed a valid pose.
	 * The caller owns the component and asset lifetimes on the game thread.
	 */
	bool SamplePoseLayers(UPoseableMeshComponent& Body, int32 AtMs, TConstArrayView<FDskPoseLayer> Layers,
		FString& Error, int32* OutActiveLayers = nullptr);
}
