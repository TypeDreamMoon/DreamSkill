// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCompiler.h"
#include "DreamSkillParser.h"

namespace UE::DreamSkill::Compiler
{
	/** Resolve against a snapshot of parsed source files keyed by normalized absolute path.
	 * The source files are never changed. On failure, append issues and leave Out unchanged.
	 * On success, spans address Out.Source and each node also points back to its authoring site. */
	DREAMSKILLCOMPILER_API bool Expand(const TMap<FString, Lang::FDocument>& Documents, const FString& File,
		Lang::FDocument& Out, TArray<FIssue>& Issues);
}
