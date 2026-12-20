// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UDreamSkillSet;
class UGameInstance;
class UTextureRenderTarget2D;
class UWorld;
struct FMinimalViewInfo;

namespace UE::DreamSkill::Sandbox
{
	struct FFrame;

	class FShow
	{
	public:
		FShow();
		~FShow();

		bool Initialize(UGameInstance* Game, UWorld& Battle, UWorld* Ocean, FString& Error);
		void Sample(const FFrame& Frame, UDreamSkillSet* ActiveSet, FMinimalViewInfo& InOut, UTextureRenderTarget2D* Output);
		void SetMuted(bool bMuted);
		bool InOcean() const;
		void Stop();
		FString Status() const;

	private:
		struct FImpl;
		TUniquePtr<FImpl> Impl;
	};
}
