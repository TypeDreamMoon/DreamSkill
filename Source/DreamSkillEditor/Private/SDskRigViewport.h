// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Camera/CameraTypes.h"
#include "SEditorViewport.h"

class FPreviewScene;

namespace UE::DreamSkill::Editor
{
	/** Both the inset and the full-screen follow view use the sampled camera's DOF.
	 * Fixed exposure is applied to each viewport's view family, never the preview world. */
	class FDskLensClient : public FEditorViewportClient
	{
	public:
		using FEditorViewportClient::FEditorViewportClient;
		virtual FLinearColor GetBackgroundColor() const override;
		virtual void OverridePostProcessSettings(FSceneView& View) override;
		TOptional<FMinimalViewInfo> Applied;
	};

	class SDskRigViewport final : public SEditorViewport
	{
	public:
		SLATE_BEGIN_ARGS(SDskRigViewport) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&, TSharedRef<FPreviewScene> InScene);
		void Present(const FMinimalViewInfo& Lens, int32 Ms, float EV);
		bool Drawn() const;
		bool Read(FMinimalViewInfo& Out, int32& Ms) const;
		virtual bool SupportsKeyboardFocus() const override { return false; }

	private:
		virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
		TSharedPtr<FPreviewScene> Scene;
	};
}
