// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCompiler.h"

namespace UE::DreamSkill::Compiler
{
	/** Resolve one expanded action. Replace only its duration, instant flag and timeline arrays on success.
	 * Clips stay in source order. Stable IDs and references to other definitions belong to the enclosing compiler. */
	DREAMSKILLCOMPILER_API bool LowerTimeline(const Lang::FDocument& Doc, int32 ActionIndex, int32 FrameRate,
		FDreamSkillAction& Out, TArray<FIssue>& Issues);
}
