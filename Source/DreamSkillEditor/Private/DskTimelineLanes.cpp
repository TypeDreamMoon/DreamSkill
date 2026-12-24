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
		TArray<FName> Tracks;
		TMap<FName, TArray<int32>> Groups;
		for (int32 I = 0; I < Rows.Num(); ++I)
		{
			const FName Track = Rows[I].Track;
			if (!Groups.Contains(Track)) { Tracks.Add(Track); }
			Groups.FindOrAdd(Track).Add(I);
			++TrackCounts.FindOrAdd(Track);
		}
		// Keep Rows in compiler order for ID lookup, copy/paste and animation binding.
		if (const auto* Order = Orders.Find(ActionId))
		{
			Tracks.StableSort([Order](FName A, FName B)
			{
				const int32 Left = Order->IndexOfByKey(A), Right = Order->IndexOfByKey(B);
				return Left != INDEX_NONE && (Right == INDEX_NONE || Left < Right);
			});
		}
		if (auto* View = TrackViews.Find(ActionId); View && !Groups.Contains(View->Solo)) { View->Solo = NAME_None; }
		for (FName Track : Tracks)
		{
			if (!TrackView().Visible(Track)) { continue; }
			const auto& Members = Groups.FindChecked(Track);
			const int32 Head = Lanes.Num();
			if (Members.Num() > 1 && FoldedTracks.Contains(Track))
			{
				Lanes.Add(FLane{Track, NAME_None, Members, true, true});
				continue;
			}
			TArray<FName> Vacant;
			if (Track == TEXT("anim")) { Vacant = ChannelsByName; }
			for (int32 I : Members)
			{
				Lanes.Add(FLane{Track, Rows[I].Channel, {I}});
				Vacant.Remove(Rows[I].Channel);
			}
			Lanes[Head].bHead = true;
			Lanes[Head].bToggle = Members.Num() > 1;
			for (FName Name : Vacant) { Lanes.Add(FLane{Track, Name, {}}); }
		}
		Invalidate(EInvalidateWidgetReason::Layout);
	}

	void SDskTimeline::ResetLaneOrder()
	{
		Orders.Remove(ActionId);
		RebuildLanes();
	}

	void SDskTimeline::ClearLaneOrders()
	{
		Orders.Reset();
		TrackViews.Reset();
		FoldedTracks.Reset();
		RebuildLanes();
	}

	int32 SDskTimeline::Insertion(float Y) const
	{
		const int32 At = LaneAt(Y);
		if (!Lanes.IsValidIndex(At)) { return At < 0 ? 0 : Lanes.Num(); }
		int32 Begin = At, End = At + 1;
		while (Begin > 0 && !Lanes[Begin].bHead) { --Begin; }
		while (End < Lanes.Num() && !Lanes[End].bHead) { ++End; }
		return Y < Top() + (Begin + End) * RowHeight * .5f ? Begin : End;
	}

	void SDskTimeline::FinishReorder(float Y)
	{
		const int32 At = Insertion(Y);
		TArray<FName> Order;
		for (int32 I = 0; I <= Lanes.Num(); ++I)
		{
			if (I == At) { Order.Add(MovingTrack); }
			if (I < Lanes.Num() && Lanes[I].bHead && Lanes[I].Track != MovingTrack) { Order.Add(Lanes[I].Track); }
		}
		Orders.Add(ActionId, MoveTemp(Order));
		MovingTrack = NAME_None;
		InsertLine = INDEX_NONE;
		RebuildLanes();
	}

	bool SDskTimeline::ChannelDrop(FVector2f Point, int32 ClipIndex)
	{
		TargetLane = INDEX_NONE;
		DropIssue.Reset();
		if (!OnChangeChannel || bTrim || Selection.Num() != 1 || !Rows.IsValidIndex(ClipIndex)
			|| Rows[ClipIndex].Track != TEXT("anim") || FMath::Abs(Point.Y - StartPoint.Y) < 6.f) { return false; }
		const int32 To = LaneAt(Point.Y);
		if (To == LaneAt(StartPoint.Y)) { return false; }
		const auto& Clip = Rows[ClipIndex];
		if (!Lanes.IsValidIndex(To) || Lanes[To].Track != TEXT("anim") || Lanes[To].Channel.IsNone())
		{
			DropIssue = TEXT("请拖到展开的动画通道");
			return true;
		}
		const FName Target = Lanes[To].Channel;
		if (Target == Clip.Channel) { return false; }
		TargetLane = To;
		for (const auto& Other : Rows)
		{
			if (Other.Track != TEXT("anim") || Other.Channel != Target) { continue; }
			if (Clip.StartMs < (Other.EndMs < 0 ? Duration : Other.EndMs) && Other.StartMs < (Clip.EndMs < 0 ? Duration : Clip.EndMs))
			{
				DropIssue = TEXT("该通道在此时段已被占用");
				break;
			}
		}
		return true;
	}

	FCursorReply SDskTimeline::OnCursorQuery(const FGeometry& Geo, const FPointerEvent& Event) const
	{
		if (LensIndex != INDEX_NONE) { return FCursorReply::Cursor(EMouseCursor::GrabHandClosed); }
		if (!MovingTrack.IsNone()) { return FCursorReply::Cursor(EMouseCursor::GrabHandClosed); }
		if (!DropIssue.IsEmpty()) { return FCursorReply::Cursor(EMouseCursor::SlashedCircle); }
		const FVector2f Point = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		if (OnRigEdit && FindLensKey(Geo, Point) != INDEX_NONE) { return FCursorReply::Cursor(EMouseCursor::GrabHand); }
		const int32 Row = LaneAt(Point.Y);
		if (Point.X >= Grip && Point.X < Header && Lanes.IsValidIndex(Row) && Lanes[Row].bHead && CanReorder())
		{
			return FCursorReply::Cursor(EMouseCursor::GrabHand);
		}
		return FCursorReply::Unhandled();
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
		if (TrackViews.Contains(ActionId))
		{
			TSet<FGuid> Blocked;
			for (const auto& Row : Rows) { if (!AllowsTrack(Row.Track)) { Blocked.Add(Row.StableId); } }
			Ids.RemoveAll([&Blocked](FGuid Id) { return Blocked.Contains(Id); });
		}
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
			if (!AllowsTrack(Lanes[Row].Track)) { continue; }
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
		LensIndex = INDEX_NONE;
		if (bSelecting || Drag != INDEX_NONE) { Selection = Before; }
		MovingTrack = NAME_None;
		InsertLine = TargetLane = INDEX_NONE;
		DropIssue.Reset();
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
			const bool bGesture = LensIndex != INDEX_NONE || Drag != INDEX_NONE || bSelecting || bScrub || !MovingTrack.IsNone();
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
				for (const auto& Row : Rows) { if (AllowsTrack(Row.Track)) { Selection.Add(Row.StableId); } }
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
