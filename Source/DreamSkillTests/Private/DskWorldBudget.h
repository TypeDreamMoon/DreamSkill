// Copyright DreamMoon. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
namespace UE::DreamSkill::Tests
{
	/** At a safe test boundary only. Never collect a partially constructed host. */
	void CheckTestWorldBudget();
}
#endif
