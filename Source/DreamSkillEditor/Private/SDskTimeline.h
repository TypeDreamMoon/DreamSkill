// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillDefinition.h"
#include "Widgets/SLeafWidget.h"

namespace UE::DreamSkill::Editor
{
	class SDskTimeline final : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskTimeline) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&) { SetClipping(EWidgetClipping::ClipToBounds); }
		void Populate(const FDreamSkillAction* Action, int32 Rate);
		void Zoom(float Factor);
		void FocusClip(FGuid Id) { Selected = Id; Invalidate(EInvalidateWidgetReason::Paint); }
		bool bSnap = true;
		float MinimumWidth() const { return Width; }
		void Seek(int32 Ms);
		TFunction<void(int32)> OnSeek;
		TFunction<void(FGuid, int32, int32)> OnCommit;
		TFunction<void(FGuid)> OnPick;

	private:
		virtual bool SupportsKeyboardFocus() const override { return true; }
		virtual FVector2D ComputeDesiredSize(float) const override;
		virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
			int32, const FWidgetStyle&, bool) const override;
		virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
		virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
		virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
		virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override;
		float X(const FGeometry& Geometry, int32 Ms) const;
		int32 ToTime(const FGeometry& Geometry, float Pixel, bool bFree) const;
		TArray<FDreamSkillClip> Rows;
		TMap<FName, int32> Markers;
		int32 Duration = 0, FrameRate = 60, CursorMs = 0;
		float Width = 480.f;
		FGuid Selected;
		int32 Drag = INDEX_NONE;
		bool bTrim = false;
		int32 Anchor = 0, Offset = 0;
	};
}
