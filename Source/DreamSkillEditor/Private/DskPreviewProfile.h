// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Editor
{
	/** Portable, editor-only soft references. No pose, actor, gameplay or machine-local state. */
	struct FDskPreviewProfile
	{
		FSoftObjectPath Mesh, Weapon, Opponent, Idle, Flinch;
		FName Socket = TEXT("hand_r");
		FTransform Grip = FTransform::Identity;
		FTransform MeshToActor = FTransform::Identity;
		bool bLockRootMotion = false;
		TMap<FName, FSoftObjectPath> Resources;

		static FString Path(const FString& Entry);
		/** Missing sidecars are normal. A non-empty revision is the validated previous file text. */
		static bool Read(const FString& Entry, FDskPreviewProfile& Out, FString& Revision, FString& Error);
		bool Write(const FString& Entry, FString& Revision, FString& Error) const;
	};
}
