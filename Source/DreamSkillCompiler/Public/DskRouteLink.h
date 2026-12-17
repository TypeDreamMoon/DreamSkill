// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCompiler.h"

namespace UE::DreamSkill::Compiler
{
	/** Merge internal and external routes for one assembly. Replaces Out only on success,
	 * appends diagnostics to Issues. Stable IDs are assigned by the enclosing compiler. */
	DREAMSKILLCOMPILER_API bool LinkRoutes(const Lang::FDocument& SetDoc, const FString& RouteFile,
		const Lang::FRouteDocument& External, const TMap<FName, FDreamSkillDefinition>& Slots,
		TArray<FDreamSkillRoute>& Out, TArray<FIssue>& Issues);
}
