// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillClocks.h"
#include "DreamSkillLeases.h"

/** Value-only view for local authority diagnostics. No provider or writable participant escapes. */
struct DREAMSKILLRUNTIME_API FDreamSkillSessionSnapshot
{
	FDreamSkillActionHandle Handle;
	TArray<FDreamSkillRoleDeclaration> Declarations;
	TMap<FName, FString> Sources;
	TMap<FName, FString> Owners;
	TMap<FName, int32> Counts;
	TMap<FName, int64> TimesMs;
	FName PairVariant, PairOutcome;
	bool bPairLocked = false, bPairCommitted = false;
};
