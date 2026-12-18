// Copyright DreamMoon. All Rights Reserved.

#include "SDskRigViewport.h"
#include "PreviewScene.h"
#include "SceneView.h"
#include "Styling/StyleColors.h"

namespace UE::DreamSkill::Editor
{
	FLinearColor FDskLensClient::GetBackgroundColor() const { return FStyleColors::Header.GetSpecifiedColor(); }

	void FDskLensClient::OverridePostProcessSettings(FSceneView& View)
	{
		if (Applied.IsSet()) { View.OverridePostProcessSettings(Applied->PostProcessSettings, Applied->PostProcessBlendWeight); }
	}

	class FInsetClient final : public FDskLensClient
	{
	public:
		using FDskLensClient::FDskLensClient;
		using FDskLensClient::Draw;
		virtual void Draw(FViewport* InViewport, FCanvas* Canvas) override
		{
			const uint64 Frame = Requested;
			FDskLensClient::Draw(InViewport, Canvas);
			Rendered = Frame;
		}

		int32 TimeMs = INDEX_NONE;
		uint64 Requested = 0, Rendered = 0;
	};

	void SDskRigViewport::Construct(const FArguments&, TSharedRef<FPreviewScene> InScene)
	{
		Scene = InScene;
		SEditorViewport::Construct(SEditorViewport::FArguments());
	}

	TSharedRef<FEditorViewportClient> SDskRigViewport::MakeEditorViewportClient()
	{
		TSharedRef<FEditorViewportClient> Result = MakeShareable(
			new FInsetClient(nullptr, Scene.Get(), SharedThis(this)),
			[KeepAlive = Scene](FEditorViewportClient* Old) { delete Old; });
		Result->SetViewMode(VMI_Lit);
		Result->SetRealtime(false);
		Result->bDrawAxes = false;
		Result->ExposureSettings.bFixed = true;
		Result->EngineShowFlags.SetDepthOfField(true);
		return Result;
	}

	void SDskRigViewport::Present(const FMinimalViewInfo& Lens, int32 Ms, float EV)
	{
		auto& Camera = static_cast<FInsetClient&>(*Client);
		Camera.Applied = Lens;
		Camera.SetViewLocation(Lens.Location);
		Camera.SetViewRotation(Lens.Rotation);
		Camera.ViewFOV = Lens.FOV;
		Camera.ExposureSettings.FixedEV100 = EV;
		Camera.TimeMs = Ms;
		++Camera.Requested;
		Camera.Invalidate();
	}

	bool SDskRigViewport::Drawn() const
	{
		const auto& Camera = static_cast<const FInsetClient&>(*Client);
		return Camera.Requested && Camera.Rendered == Camera.Requested;
	}

	bool SDskRigViewport::Read(FMinimalViewInfo& Out, int32& Ms) const
	{
		const auto& Camera = static_cast<const FInsetClient&>(*Client);
		if (!Camera.Applied.IsSet()) { return false; }
		Out = Camera.Applied.GetValue();
		Out.Location = Camera.GetViewLocation();
		Out.Rotation = Camera.GetViewRotation();
		Out.FOV = Camera.ViewFOV;
		Ms = Camera.TimeMs;
		return true;
	}
}
