// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillExclusiveAbility.h"
#include "NativeGameplayTags.h"

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_DreamSkillExclusive, "DreamSkill.Ability.Exclusive");

UDreamSkillExclusiveAbility::UDreamSkillExclusiveAbility()
{
	BlockAbilitiesWithTag.AddTag(TAG_DreamSkillExclusive.GetTag());
	SetAssetTags(BlockAbilitiesWithTag);
}
