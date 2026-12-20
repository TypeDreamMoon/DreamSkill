// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillSandboxTypes.h"

namespace UE::DreamSkill::Sandbox
{
	/** Owns a generation of the battlefield and, with rendering, its independent performance set. */
	class FWorlds
	{
	public:
		FWorlds();
		~FWorlds();
		bool Start(UGameInstance* Host, const FConfig& Config, FString& Error);
		bool Poll(FString& Error) const;
		bool Advance(FString& Error);
		void Stop();
		UWorld* Battle() const;
		UWorld* Ocean() const;
		UGameInstance* Game() const;
		bool UsesRealm() const;
	private:
		struct FRun;
		TSharedPtr<FRun> Run;
	};
}
