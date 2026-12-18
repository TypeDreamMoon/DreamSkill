// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillSession.h"

struct FDreamSkillSession
{
	~FDreamSkillSession();
	FDreamSkillActionHandle Handle;
	TWeakObjectPtr<AActor> Owner;
	TArray<FDreamSkillRoleDeclaration> Roles;
	TSharedPtr<FDreamSkillRoleBindings> Bindings = MakeShared<FDreamSkillRoleBindings>();
	TSharedPtr<FDreamSkillLeaseTable> Table;
	FDreamSkillLeaseHandle Lease;
	FDreamSkillLeaseHandle ToInherit;
	int32 Held = 0;
	FDreamSkillClocks Clocks;
	TSet<FGuid> Signals;
	bool Reserve(FString& Error, const FDreamSkillSession* Previous = nullptr);
	bool Step(int32 TimeMs, FString& Error);
	bool Resolve(EDreamSkillRoleTiming Timing, FString& Error);
};
