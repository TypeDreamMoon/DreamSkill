// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Editor
{
	class FWorkspace;

	/** Rewrite only the channel of one locally authored animation, retaining its interval and options. */
	bool ChangeAnimationChannel(FWorkspace& Workspace, FName State, FGuid Id, FName Target, FString& Error);
}
