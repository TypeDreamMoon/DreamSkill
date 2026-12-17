// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillAnimationTypes.h"

class UAbilitySystemComponent;
class UAnimInstance;
class UGameplayAbility;

/** Game-thread playback for a single action. The caller owns animation ticking and the action clock. */
struct DREAMSKILLANIMATION_API FDreamSkillMontagePlayer : FNoncopyable
{
	FDreamSkillMontagePlayer();
	~FDreamSkillMontagePlayer();

	/** Start a bound plan. Supply both GAS objects for ability-owned master playback, or neither. */
	bool Start(UAnimInstance* Anim, UAbilitySystemComponent* ASC, UGameplayAbility* Ability,
		const FDreamSkillActionHandle& Handle, const FDreamSkillPlayback& Data, FString& Error);

	/** Sample after the animation update. FallbackMs is absolute action time for plans without a master.
	 * At the action end this returns DurationMs and releases all still-owned montage instances. */
	bool Update(const FDreamSkillActionHandle& Handle, int32 FallbackMs, int32& OutLocalMs, FString& Error);
	bool Stop(const FDreamSkillActionHandle& Handle);

	/** Current owned instances only. Position is absolute montage time in seconds, phase is section-local. */
	TArray<FDreamSkillLayerSample> Samples() const;

private:
	struct FSession;
	TUniquePtr<FSession> Session;
	bool bBusy = false;
};
