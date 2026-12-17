// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillParser.h"

namespace UE::DreamSkill::Lang
{
	/** Four spaces per level. Preserve spelling, comments, BOM and each line terminator.
	 * Only indentation and trailing whitespace outside comments change. On error OutText is untouched. */
	DREAMSKILLLANG_API bool Format(const FString& Source, FString& OutText, TArray<FDiagnostic>& OutDiagnostics,
		const FString& FilePath = {});

	/** One inverse edit, valid only for the exact source revision produced by RewriteTime. */
	struct DREAMSKILLLANG_API FTimeEdit
	{
		FString FilePath;
		FString ExpectedSource;
		FSpan ReplacedSpan;
		FString Original;
	};

	/** Target must cover one whole timeline endpoint or a time-valued field or constant.
	 * Replacement is a single time expression. On success Document contains the reparsed text.
	 * This is a syntax edit. Resolving markers and checking time bounds belong to compilation. */
	DREAMSKILLLANG_API bool RewriteTime(FDocument& Document, FSpan Target, const FString& Replacement,
		FTimeEdit& OutEdit, TArray<FDiagnostic>& OutDiagnostics);

	/** Refuse stale edits, including unrelated text changes since the edit. Failure leaves Document intact. */
	DREAMSKILLLANG_API bool UndoTimeEdit(FDocument& Document, const FTimeEdit& Edit, TArray<FDiagnostic>& OutDiagnostics);
}
