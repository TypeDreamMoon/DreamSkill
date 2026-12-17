// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillSource.h"

namespace UE::DreamSkill::Lang
{
	/** One authored edge. From and Id form its scoped key, including for Override. */
	struct DREAMSKILLLANG_API FRoute
	{
		FString Id, From, Destination, Trigger, Window, Priority, Fallback;
		/** Unevaluated expression as written, excluding the when keyword. */
		FString Guard;
		bool bOverride = false;
		FSpan Span;
	};

	struct DREAMSKILLLANG_API FRouteDocument
	{
		FString Name;
		TArray<FRoute> Routes;
	};

	/** Read a SkillComponent StateTree containing a SkillRoutes block. Replaces both outputs.
	 * Slot resolution and matching overrides to existing internal edges belong to assembly. */
	DREAMSKILLLANG_API bool ParseRoutes(const FString& Source, FRouteDocument& Out, TArray<FDiagnostic>& Diagnostics);
}
