// Copyright DreamMoon. All Rights Reserved.

#include "SDskTimeline.h"
#include "InputCoreTypes.h"
#include "Algo/BinarySearch.h"

namespace UE::DreamSkill::Editor
{
	void SDskTimeline::RebuildLanes()
	{
		Lanes.Reset();
		TrackCounts.Reset();
		TMap<FName, int32> First;
		for (int32 I = 0; I < Rows.Num(); ++I)
		{
			const FName Track = Rows[I].Track;
			++TrackCounts.FindOrAdd(Track);
			if (FoldedTracks.Contains(Track) && First.Contains(Track))
			{
				Lanes[First[Track]].Members.Add(I);
				continue;
			}
			const int32 Index = Lanes.AddDefaulted();
			Lanes[Index].Members.Add(I);
			First.FindOrAdd(Track, Index);
		}
		for (const auto& Pair : First) { Lanes[Pair.Value].bToggle = TrackCounts[Pair.Key] > 1; }
		Invalidate(EInvalidateWidgetReason::Layout);
	}

	void SDskTimeline::ToggleFold(FName Track)
	{
		if (!FoldedTracks.Remove(Track)) { FoldedTracks.Add(Track); }
		RebuildLanes();
	}

	void SDskTimeline::FoldAll()
	{
		bool bExpand = true;
		for (const auto& Pair : TrackCounts)
		{
			if (Pair.Value > 1 && !FoldedTracks.Contains(Pair.Key)) { FoldedTracks.Add(Pair.Key); bExpand = false; }
		}
		if (bExpand) { FoldedTracks.Reset(); }
		RebuildLanes();
	}

	void SDskTimeline::SetSelection(TArray<FGuid> Ids)
	{
		Selection = MoveTemp(Ids);
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void SDskTimeline::FocusClip(FGuid Id)
	{
		if (!Id.IsValid()) { SetSelection({}); }
		else if (!Selection.Contains(Id)) { SetSelection({Id}); }
	}

	void SDskTimeline::NotifySelection()
	{
		if (OnPick) { OnPick(Selection.IsEmpty() ? FGuid() : Selection.Last()); }
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	int32 SDskTimeline::HitClip(const FGeometry& Geo, FVector2f Point) const
	{
		const int32 Row = FMath::FloorToInt((Point.Y - Top()) / RowHeight);
		if (!Lanes.IsValidIndex(Row)) { return INDEX_NONE; }
		int32 Best = INDEX_NONE;
		float Nearest = MAX_flt;
		for (int32 I : Lanes[Row].Members)
		{
			const auto& Clip = Rows[I];
			const float Start = X(Geo, Clip.StartMs);
			const float End = X(Geo, FMath::Max(Clip.StartMs, Clip.EndMs));
			if (Point.X < Header) { return I; }
			const float Gap = FMath::Abs(Point.X - FMath::Clamp(Point.X, Start, End));
			if (Gap <= 6 && Gap < Nearest) { Best = I; Nearest = Gap; }
		}
		return Best;
	}

	void SDskTimeline::BoxSelect(const FGeometry& Geo, FVector2f Point)
	{
		EndPoint = Point;
		Selection = bAdditive ? Before : TArray<FGuid>();
		const FVector2f Min = StartPoint.ComponentMin(Point);
		const FVector2f Max = StartPoint.ComponentMax(Point);
		for (int32 Row = 0; Row < Lanes.Num(); ++Row)
		{
			const float Y = Top() + Row * RowHeight;
			if (Y + RowHeight - 3 < Min.Y || Y + 3 > Max.Y) { continue; }
			for (int32 I : Lanes[Row].Members)
			{
				const auto& Clip = Rows[I];
				const int32 End = FMath::Max(Clip.EndMs, Clip.StartMs);
				if (X(Geo, Clip.StartMs) <= Max.X && X(Geo, End) >= Min.X) { Selection.AddUnique(Clip.StableId); }
			}
		}
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	int32 SDskTimeline::Snapped(const FGeometry& Geo, int32 Delta, bool bFree)
	{
		Magnet = INDEX_NONE;
		if (!Rows.IsValidIndex(Drag)) { return 0; }
		int32 Low = -Duration, High = Duration;
		TArray<int32> Edges, Targets;
		for (const auto& Clip : Rows)
		{
			const bool bSelected = Selection.Contains(Clip.StableId);
			const int32 End = FMath::Max(Clip.EndMs, Clip.StartMs);
			if (bSelected)
			{
				Low = FMath::Max(Low, bTrim ? Clip.StartMs + 1 - End : -Clip.StartMs);
				High = FMath::Min(High, Duration - End);
				if (!bTrim) { Edges.Add(Clip.StartMs); }
				if (End > Clip.StartMs) { Edges.Add(End); }
			}
			else { Targets.Add(Clip.StartMs); Targets.Add(End); }
		}
		if (Low > High) { return 0; }
		Delta = FMath::Clamp(Delta, Low, High);
		if (bFree || !bMagnet || Delta == 0) { return Delta; }
		Targets.Add(0);
		Targets.Add(Duration);
		Targets.Add(CursorMs);
		for (const auto& Pair : Markers) { Targets.Add(Pair.Value); }
		for (const auto& Camera : Cameras) { Targets.Add(Camera.StartMs); Targets.Add(Camera.EndMs); }
		Targets.Sort();
		float Distance = 7.f;
		int32 Best = Delta;
		for (int32 Edge : Edges)
		{
			const int32 Proposed = Edge + Delta;
			const int32 Right = Algo::LowerBound(Targets, Proposed);
			for (int32 I = Right - 1; I <= Right; ++I)
			{
				if (!Targets.IsValidIndex(I)) { continue; }
				const int32 Adjusted = Targets[I] - Edge;
				const float Diff = FMath::Abs(X(Geo, Proposed) - X(Geo, Targets[I]));
				if (Adjusted >= Low && Adjusted <= High && Diff < Distance)
				{
					Magnet = Targets[I];
					Best = Adjusted;
					Distance = Diff;
				}
			}
		}
		return Best;
	}

	void SDskTimeline::CancelGesture()
	{
		if (bSelecting || Drag != INDEX_NONE) { Selection = Before; }
		Drag = Magnet = INDEX_NONE;
		bSelecting = bScrub = false;
		Offset = 0;
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	FReply SDskTimeline::OnKeyDown(const FGeometry&, const FKeyEvent& Event)
	{
		const FKey Key = Event.GetKey();
		if (Key == EKeys::Escape)
		{
			const bool bGesture = Drag != INDEX_NONE || bSelecting || bScrub;
			CancelGesture();
			if (!bGesture) { SetSelection({}); NotifySelection(); }
			return FReply::Handled().ReleaseMouseCapture();
		}
		if (HasMouseCapture()) { return FReply::Handled(); }
		auto Send = [this](EClipCommand Op) { if (OnCommand) { OnCommand(Op); } return FReply::Handled(); };
		if (Event.IsControlDown())
		{
			if (Key == EKeys::A)
			{
				Selection.Reset();
				for (const auto& Row : Rows) { Selection.Add(Row.StableId); }
				NotifySelection();
				return FReply::Handled();
			}
			if (Key == EKeys::C) { return Send(EClipCommand::Copy); }
			if (Key == EKeys::V) { return Send(EClipCommand::Paste); }
			if (Key == EKeys::D) { return Send(EClipCommand::Duplicate); }
			if (Key == EKeys::S) { return Send(EClipCommand::Save); }
			if (Key == EKeys::Z) { return Send(Event.IsShiftDown() ? EClipCommand::Redo : EClipCommand::Undo); }
			if (Key == EKeys::Y) { return Send(EClipCommand::Redo); }
		}
		else
		{
			if (Key == EKeys::Delete) { return Send(EClipCommand::Remove); }
			if (Key == EKeys::SpaceBar && !Event.IsRepeat()) { return Send(EClipCommand::Play); }
			if (Key == EKeys::Left) { return Send(EClipCommand::Back); }
			if (Key == EKeys::Right) { return Send(EClipCommand::Forward); }
		}
		return FReply::Unhandled();
	}
}
