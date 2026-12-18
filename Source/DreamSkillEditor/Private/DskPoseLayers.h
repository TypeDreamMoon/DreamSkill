// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillAnimationTypes.h"

class UAnimSequence;
class UPoseableMeshComponent;

namespace UE::DreamSkill::Editor
{
	/** Borrowed input for one sample. Root overrides the plan mask with a mesh bone. */
	struct FDskPoseLayer
	{
		FDreamSkillAnimLayer Layer;
		UAnimSequence* Sequence = nullptr;
		FName Root;
	};

	/** Sequence phase at an absolute action time, or -1 outside the live interval. */
	float PoseLayerPhase(const FDreamSkillAnimLayer& Layer, int32 AtMs, float LengthSeconds, float RateScale = 1.f);

	/**
	 * Rebuild the local pose from reference in input order, base first. An empty view resets
	 * the mesh. Invalid active layers are skipped and the first diagnostic is returned.
	 * The caller owns the component and sequence lifetimes on the game thread.
	 */
	bool SamplePoseLayers(UPoseableMeshComponent& Body, int32 AtMs, TConstArrayView<FDskPoseLayer> Layers, FString& Error);
}
