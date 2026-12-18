// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillEffects.h"
#include "Widgets/SLeafWidget.h"

namespace UE::DreamSkill::Editor
{
	class SDskPreview;
	namespace Tests { class FEffectsWorkspace; }

	/** Read-only sampling of the authored envelopes, independent of live effect instances. */
	class SDskEffects final : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskEffects) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&, TSharedPtr<SDskPreview> InPreview);
		void Populate(const FDreamSkillAction* Action);
		void Seek(int32 TimeMs);
		void Mute(bool bEnable);
		void Filter(bool bOnlyCurrent);
		bool OnlyCurrent() const { return bOnlyCurrent; }
		bool Muted() const { return bMuted; }
		const FDreamSkillEffect* Picked() const;
		const TCHAR* Suppression(const FDreamSkillEffect& Effect) const;
		FString Summary() const;
		TFunction<void(int32)> OnJump;
		TFunction<void()> OnEdit;

	private:
		friend class FWorkspaceCapture;
		friend class Tests::FEffectsWorkspace;
		virtual FVector2D ComputeDesiredSize(float) const override;
		virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
			int32, const FWidgetStyle&, bool) const override;
		virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
		virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
		virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
		int32 TimeAt(const FGeometry&, float Pixel) const;
		float X(const FGeometry&, int32 Ms) const;
		void RebuildRows();
		static constexpr float Ruler = 25.f, Height = 24.f, Left = 248.f, Right = 198.f;
		TWeakPtr<SDskPreview> Preview;
		TArray<FDreamSkillEffect> Events;
		TArray<FDreamSkillEffect> Rows;
		FGuid ActionId;
		FName Selection;
		int32 Duration = 0, Time = 0;
		bool bMuted = false, bOnlyCurrent = false;
	};
}
