// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillSandboxTypes.h"

namespace UE::DreamSkill::Sandbox
{
	struct FTape
	{
		struct FCommand { int32 At; FInput Input; };
		struct FCheck
		{
			uint32 Signature;
			int32 Count;
		};
		TArray<FCommand> Commands;
		TArray<FCheck> History;
		int32 Next = 0;

		void Branch(int32 Ms);
		bool Verify(const FFrame& Frame, const TArray<FEvent>& Events, bool bReplay, FString& Error);
		bool Write(const FConfig& Config, const FState& State, const TArray<FEvent>& Events, const FString& Fingerprint, FString& Out) const;
	};
}
