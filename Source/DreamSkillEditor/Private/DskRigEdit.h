// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCameraRig.h"

namespace UE::DreamSkill::Editor
{
	class FWorkspace;

	namespace RigEdit
	{
		/** Merge by stable key ID. A complete replacement is validated as one workspace edit. */
		bool WriteKeys(FWorkspace& Doc, FName State, const FString& ExpectedFingerprint,
			TConstArrayView<FDreamSkillCameraKey> Keys, FString& Error);
		bool MoveKey(FWorkspace& Doc, FName State, const FString& ExpectedFingerprint,
			FName Id, FVector Position, FString& Error);
	}
}
