// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class USkeletalMesh;
class UAnimSequence;
struct FDreamSkillAction;

namespace UE::DreamSkill::Sandbox
{
	/** Editor-only in-memory bake. No authored packages or transient world objects are retained. */
	DECLARE_DELEGATE_RetVal_SixParams(bool, FPairBuilder, const FDreamSkillAction&, USkeletalMesh*, USkeletalMesh*,
		UAnimSequence*, UAnimSequence*&, UAnimSequence*&);
	DREAMSKILLSANDBOX_API FPairBuilder& TrainingPairBuilder();
}
