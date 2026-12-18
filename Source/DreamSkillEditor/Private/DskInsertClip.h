// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Editor
{
	class FWorkspace;

	enum class EInsertClip : uint8 { Animation, Niagara, Sound, Combo, Cancel, Hit, Cut, Push };

	/** Insert into a local Slot.Action and select its .dsk. Resource is a symbol (also AnimSet.X
	 * for animation). Leave it empty for a unique window name or the first declared Hit.
	 * NAME_None selects an available animation channel. Failure leaves the workspace untouched. */
	bool InsertClip(FWorkspace& Workspace, FName State, int32 StartMs, EInsertClip Kind,
		const FString& Resource, FName Channel, FGuid& OutId, FString& Error);
}
