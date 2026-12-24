// Copyright DreamMoon. All Rights Reserved.

#pragma once
#include "CoreMinimal.h"

namespace UE::DreamSkill::Compiler::Command
{
	/** Unset means the caller requested a legacy mode. Only -WriteLoadouts may mutate sources. */
	TOptional<int32> RunProduction(TConstArrayView<FString> Switches);
}
