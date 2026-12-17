// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCompiler.h"

namespace UE::DreamSkill::Compiler
{
	/**
	 * Publish one generated set below /Game/... on the game thread. The set is a stable entry
	 * point. Each revision owns new skill and stage subobjects. Existing readers can retain
	 * their old objects or immutable value snapshots. bSave=false returns a transient preview.
	 * On failure append diagnostics and leave Out and the last good revision unchanged.
	 */
	DREAMSKILLCOMPILER_API bool PublishSet(const FCompiledSet& Set, const FString& Folder, bool bSave,
		UDreamSkillSet*& Out, TArray<FIssue>& Issues);
}
