// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCompiler.h"
#include "DreamSkillDefinition.h"
#include "DreamSkillParser.h"

namespace UE::DreamSkill::Compiler
{
	/** Lower an expanded skill. Append issues and preserve Out on failure. */
	DREAMSKILLCOMPILER_API bool LowerSkill(const Lang::FDocument& Doc, int32 FrameRate,
		FDreamSkillDefinition& Out, TArray<FIssue>& Issues);
}
