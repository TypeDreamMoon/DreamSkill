// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCompiler.h"

namespace UE::DreamSkill::Editor
{
	/** Explicit user action. No package or source files are written. */
	bool ApplyToPIE(const Compiler::FCompiledSet& Draft, FString& Message);
}
