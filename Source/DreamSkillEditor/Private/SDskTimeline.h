// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillDefinition.h"
#include "DreamSkillPair.h"
#include "DreamSkillViewer.h"
#include "DreamSkillSpacePlayer.h"
#include "DskCameraPreview.h"
#include "Widgets/SLeafWidget.h"

struct FAssetData;

namespace UE::DreamSkill::Editor
{
	namespace Tests { class FTimelineSelectionTest; class FLaneGestureTest; class FPairWorkspace; class FTimelineLensTest; }
	namespace Tests { class FStarfallPreview; class FRigViewportTest; class FStarfallSpace; }

	enum class EClipCommand : uint8 { Copy, Paste, Duplicate, Remove, Undo, Redo, Save, Play, Back, Forward };

	class SDskTimeline final : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskTimeline) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&) { SetClipping(EWidgetClipping::ClipToBounds); }
		void Populate(const FDreamSkillAction* Action, int32 Rate, TConstArrayView<FDskCameraMarker> Shots = {},
			const TMap<FName, FName>& Channels = {});
		void ResetLaneOrder();
		void ClearLaneOrders();
		/** Timeline edit guard. Source text and playback are intentionally unaffected. */
		bool AllowsTrack(FName Track) const;
		bool AllowsClip(FGuid Id) const;
		void Zoom(float Factor);
		void FocusClip(FGuid Id);
		void SetSelection(TArray<FGuid> Ids);
		const TArray<FGuid>& GetSelection() const { return Selection; }
		int32 EndTime() const { return Span; }
		void FoldAll();
		bool bMagnet = true;
		bool bSnap = true;
		float MinimumWidth() const { return Width; }
		void Seek(int32 Ms);
		void PairHolds(int32 A, int32 B) { HeldA = A; HeldB = B; Invalidate(EInvalidateWidgetReason::Paint); }
		TFunction<void(int32)> OnPairHold;
		TFunction<void(FName, int32)> OnRigPick;
		TFunction<void(const FDreamSkillCameraKey&)> OnRigEdit;
		void SelectRigKey(FName Id) { RigSelection = Id; Invalidate(EInvalidateWidgetReason::Paint); }
		TFunction<EDreamSkillViewPolicy()> ReadViewPolicy;
		TFunction<FDreamSkillSpaceSample(int32)> ReadSpaceDemo;
		TFunction<void(int32)> OnSeek;
		TFunction<void(FGuid, int32, int32)> OnCommit;
		TFunction<void(FGuid)> OnPick;
		TFunction<void(TArray<FGuid>, int32)> OnBatchMove;
		TFunction<void(FGuid, FName)> OnChangeChannel;
		TFunction<void(EClipCommand)> OnCommand;
		TFunction<void(FDskCameraMarker)> OnShot;
		TFunction<TSharedRef<SWidget>(int32)> OnMenu;
		TFunction<void(const FAssetData&, int32)> OnAsset;
		TFunction<void(const FAssetData&, int32, FName)> OnChannelAsset;
		TFunction<void(FString)> OnError;

	private:
		friend class Tests::FTimelineSelectionTest;
		friend class Tests::FTimelineLensTest;
		friend class Tests::FPairWorkspace;
		friend class Tests::FStarfallPreview;
		friend class Tests::FStarfallSpace;
		friend class Tests::FRigViewportTest;
		friend class Tests::FLaneGestureTest;
		friend class FWorkspaceCapture;
		static constexpr float Header = 166.f, Ruler = 43.f, RowHeight = 27.f;
		static constexpr float Grip = Header - 20.f;
		struct FLane
		{
			FName Track, Channel;
			TArray<int32> Members;
			bool bHead = false, bToggle = false;
			bool Folded() const { return Members.Num() > 1; }
		};
		void RebuildLanes();
		struct FTrackView
		{
			TSet<FName> Locked, Hidden;
			FName Solo;
			bool Visible(FName Track) const { return Solo.IsNone() ? !Hidden.Contains(Track) : Solo == Track; }
		};
		enum class ETrackOp : uint8 { Lock, Hide, Solo, Reveal, Reset };
		TMap<FGuid, FTrackView> TrackViews;
		const FTrackView& TrackView() const;
		bool CanReorder() const;
		void ChangeTrackView(FName Track, ETrackOp Op);
		TSharedRef<SWidget> TrackMenu(FName Track);
		int32 LaneAt(float Y) const { return FMath::FloorToInt((Y - Top()) / RowHeight); }
		int32 Insertion(float Y) const;
		void FinishReorder(float Y);
		bool ChannelDrop(FVector2f Point, int32 ClipIndex);
		virtual FCursorReply OnCursorQuery(const FGeometry&, const FPointerEvent&) const override;
		void ToggleFold(FName Track);
		int32 HitClip(const FGeometry& Geo, FVector2f Point) const;
		void BoxSelect(const FGeometry& Geo, FVector2f Point);
		void NotifySelection();
		void CancelGesture();
		int32 Snapped(const FGeometry& Geo, int32 Delta, bool bFree);
		float RigTop() const { return Ruler + (Cameras.Num() ? RowHeight : 0.f); }
		static constexpr float LensHeight = 76.f;
		float ViewTop() const { return RigTop() + (Rig.bEnabled ? RowHeight + LensHeight : 0.f); }
		float LensY(float FOV) const;
		int32 FindLensKey(const FGeometry& Geo, FVector2f Point) const;
		void DragLens(const FGeometry& Geo, FVector2f Point, const FPointerEvent& Event);
		TSharedRef<SWidget> LensMenu(int32 KeyIndex);
		float SpaceTop() const { return ViewTop() + (Viewer.bEnabled ? RowHeight : 0.f); }
		float PairTop() const { return SpaceTop() + (Space.bEnabled ? RowHeight : 0.f); }
		float Top() const { return PairTop() + (PairSpec.bEnabled ? 3.f * RowHeight : 0.f); }
		virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent&) override;
		virtual bool SupportsKeyboardFocus() const override { return true; }
		virtual FVector2D ComputeDesiredSize(float) const override;
		virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
			int32, const FWidgetStyle&, bool) const override;
		virtual FReply OnDragOver(const FGeometry&, const FDragDropEvent&) override;
		virtual FReply OnDrop(const FGeometry&, const FDragDropEvent&) override;
		virtual void OnDragLeave(const FDragDropEvent&) override;
		virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
		virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
		virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
		virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override;
		static float PlotWidth(const FGeometry& Geo);
		float X(const FGeometry& Geometry, int32 Ms) const;
		int32 ToTime(const FGeometry& Geometry, float Pixel, bool bFree) const;
		TArray<FDreamSkillClip> Rows;
		FDreamSkillPairSpec PairSpec;
		FDreamSkillViewSpec Viewer;
		FDreamSkillSpaceSpec Space;
		FDreamSkillCameraRig Rig;
		FName RigSelection;
		int32 LensIndex = INDEX_NONE;
		FDreamSkillCameraKey LensPreview;
		float MinLens = 5.f, MaxLens = 170.f;
		uint64 Revision = 0;
		int32 HeldA = INDEX_NONE, HeldB = INDEX_NONE;
		TArray<FDskCameraMarker> Cameras;
		TArray<FLane> Lanes;
		FGuid ActionId;
		TMap<FGuid, TArray<FName>> Orders;
		TArray<FName> ChannelsByName;
		FName MovingTrack;
		int32 InsertLine = INDEX_NONE, TargetLane = INDEX_NONE, AssetLane = INDEX_NONE;
		FString DropIssue;
		TMap<FName, int32> TrackCounts;
		TSet<FName> FoldedTracks;
		TArray<FGuid> Selection, Before;
		FVector2f StartPoint = {}, EndPoint = {};
		bool bSelecting = false, bAdditive = false, bScrub = false;
		int32 Span = 0, Magnet = INDEX_NONE;
		TMap<FName, int32> Markers;
		int32 Duration = 0, FrameRate = 60, CursorMs = 0;
		float Width = 480.f;
		int32 Drag = INDEX_NONE, HoverMs = INDEX_NONE;
		int32 DropTime(const FGeometry&, const FPointerEvent&) const;
		bool bTrim = false;
		int32 Anchor = 0, Offset = 0;
	};
}
