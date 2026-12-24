// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Compiler
{
	/** A fully resolved preview binding. Never loads an asset or instantiates an actor. */
	struct FResolvedProfile
	{
		static constexpr int32 MaxDepth = 16;
		static constexpr int32 MaxBytes = 256 * 1024;
		static constexpr int32 MaxResources = 512;

		FSoftObjectPath Mesh, Weapon, Opponent, Idle, Flinch, ReferencePose;
		FName Socket = TEXT("hand_r");
		FTransform Grip = FTransform::Identity;
		FTransform MeshToActor = FTransform::Identity;
		bool bLockRootMotion = false;
		TMap<FName, FSoftObjectPath> Resources;
		/** From the requested file to the standalone root, inclusive. */
		TArray<FString> Dependencies;
	};

	/** File and Read use the same root-relative, slash-separated keys. A child can only extend a sibling. */
	DREAMSKILLCOMPILER_API bool ResolveProfile(const FString& File, TFunctionRef<bool(const FString&, FString&)> Read,
		FResolvedProfile& Out, FString& Error);
}
