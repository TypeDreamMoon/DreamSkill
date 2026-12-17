// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCompiler.h"

class UStateTree;

namespace UE::DreamSkill::Compiler
{
	/** Immutable companion package. A different set fingerprint never replaces a running graph. */
	DREAMSKILLCOMPILER_API FString SkillTreePackage(const UDreamSkillSet& Set, const FString& Folder);

	/** Build the already linked route table into native StateTree nodes. A preview returns
	 * a transient tree. Hold a strong reference while using it. Leave Out unchanged on error. */
	DREAMSKILLCOMPILER_API bool BuildSkillTree(const UDreamSkillSet& Set, const FString& Folder, bool bSave,
		UStateTree*& Out, TArray<FIssue>& Issues);
}
