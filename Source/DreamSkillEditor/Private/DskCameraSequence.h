// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillDefinition.h"

class ULevelSequence;

namespace UE::DreamSkill::Editor
{
	/** Empty Folder produces a transient sequence. Direct exchange keeps the original anchor-local
	 * coordinates. Baking samples in world space using the supplied fixed role transforms. */
	bool ExportCameraSequence(const FDreamSkillAction& Action, const FString& SourceFingerprint, const FString& Folder,
		bool bBake, const FTransform& Anchor, const FTransform* Target, ULevelSequence*& Out, FString& Report);

	/** Read edited camera channels into a candidate rig. The caller owns source writeback and undo.
	 * Reject stale source, sampled exports, misaligned channels and unsupported edits atomically. */
	bool ImportCameraSequence(ULevelSequence* Sequence, const FDreamSkillAction& Current, const FString& SourceFingerprint,
		FDreamSkillCameraRig& Out, FString& Report);
}
