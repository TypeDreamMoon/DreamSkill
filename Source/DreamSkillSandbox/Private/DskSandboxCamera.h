// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillSandboxTypes.h"
#include "Engine/TextureRenderTarget2D.h"
#include "UObject/StrongObjectPtr.h"

class USceneCaptureComponent2D;
struct FMinimalViewInfo;

namespace UE::DreamSkill::Sandbox
{
	class FCamera
	{
	public:
		~FCamera();
		bool Create(UWorld& Arena, UWorld* Ocean, FString& Error);
		void Stop();
		FMinimalViewInfo FrameActors(const FFrame& Frame) const;
		void Capture(const FMinimalViewInfo& Camera, bool bOcean);
		UTextureRenderTarget2D* Output() const;
	private:
		TStrongObjectPtr<UTextureRenderTarget2D> Image;
		TWeakObjectPtr<USceneCaptureComponent2D> ArenaLens, OceanLens;
	};
}
