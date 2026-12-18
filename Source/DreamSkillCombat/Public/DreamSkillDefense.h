// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillExecution.h"

enum class EDreamSkillDefense : uint8
{
	Hit,
	Immune,
	Perfect,
	Block,
	Parry
};

/** One defender action generation. Reset on entry, including re-entry into the same action. */
struct DREAMSKILLCOMBAT_API FDreamSkillDefense
{
	/** Perfect takes precedence over immunity. Direct attacks then check parry before block.
	 * OnGrant runs once per grant name, with all matching handler calls in authored order. */
	EDreamSkillDefense Resolve(const FDreamSkillAction& Action, const FDreamSkillActionHandle& Handle,
		double LocalMs, FName DamageType, bool bBlocking, bool bParrying,
		TFunctionRef<void(FName, const TArray<FString>&)> OnGrant);

private:
	struct FWindow
	{
		int32 StartMs, EndMs;
		FName DamageType, Grant;
	};

	FDreamSkillActionHandle Bound;
	TArray<FWindow> Windows;
	TSet<FName> Granted;

	void ReadWindows(const FDreamSkillAction& Action);
};
