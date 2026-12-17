// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Compiler::Command
{
	struct FOptions
	{
		FString File, Root, Set, Out, Inspect, BuildTree;
		bool bBuild = false;
		bool bNoSave = false;
		bool bRoutes = false;

		bool Read(TConstArrayView<FString> Switches);
	};

	int32 RunSet(const FOptions& Options);
}
