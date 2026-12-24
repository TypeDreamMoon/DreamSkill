// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCompiler.h"

namespace UE::DreamSkill::Compiler
{
	/** Strictly parse a Version 1 *.cases.json document. Replaces Sets and appends
	 * diagnostics scoped to File. Does not access the filesystem or create UObjects. */
	DREAMSKILLCOMPILER_API bool ReadRouteCaseSets(const FString& File, const FString& Source,
		TArray<FString>& Sets, TArray<FIssue>& Issues);

	/** Game thread only. Publish a transient set and replay each scenario independently.
	 * Steps check post-round State and optionally Edge ("None" means no selected edge).
	 * Tags describe a single round. Grants are external observations for the active
	 * action. Neither presentation, collisions nor custom project guards are simulated.
	 * Replaces Passed with the number of successful scenarios. Appends to Issues. */
	DREAMSKILLCOMPILER_API bool VerifyRouteCases(const FCompiledSet& Set, const FString& File,
		const FString& Source, TArray<FIssue>& Issues, int32& Passed);
}
