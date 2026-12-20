// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UWorld;

namespace UE::DreamSkill::Sandbox
{
	struct FConfig;
	struct FFrame;

	class FScenery
	{
	public:
		FScenery();
		~FScenery();

		bool Build(UWorld& World, const FConfig& Config, FString& Error);
		bool BuildOcean(UWorld& World, FString& Error);
		void Update(const FFrame& Frame);
		void Stop();

	private:
		struct FImpl;
		TUniquePtr<FImpl> Impl;
	};
}
