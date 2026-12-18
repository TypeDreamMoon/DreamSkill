// Copyright DreamMoon. All Rights Reserved.

#include "SDskTimeline.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

namespace UE::DreamSkill::Editor
{
	static constexpr float Header = 136.f, Ruler = 36.f, RowHeight = 25.f;

	void SDskTimeline::Populate(const FDreamSkillAction* Action, int32 Rate)
	{
		Rows.Reset();
		Markers.Reset();
		Drag = INDEX_NONE;
		Duration = Action ? Action->DurationMs : 0;
		FrameRate = FMath::Max(Rate, 1);
		if (Action) { Rows = Action->Clips; Markers = Action->Markers; }
		Invalidate(EInvalidateWidgetReason::Layout);
	}

	void SDskTimeline::Zoom(float Factor)
	{
		Width = FMath::Clamp(Width * Factor, 480.f, 4000.f);
		Invalidate(EInvalidateWidgetReason::Layout);
	}

	void SDskTimeline::Seek(int32 Ms)
	{
		CursorMs = FMath::Clamp(Ms, 0, Duration);
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	FVector2D SDskTimeline::ComputeDesiredSize(float) const
	{
		return FVector2D(Width, Ruler + RowHeight * FMath::Max(1, Rows.Num()));
	}

	static float PlotWidth(const FGeometry& Geo)
	{
		return FMath::Max(float(Geo.GetLocalSize().X) - Header - 22.f, 1.f);
	}

	float SDskTimeline::X(const FGeometry& Geo, int32 Ms) const
	{
		return Header + PlotWidth(Geo) * (double(Ms) / FMath::Max(1, Duration));
	}

	int32 SDskTimeline::ToTime(const FGeometry& Geo, float Pixel, bool bFree) const
	{
		double Ms = FMath::Clamp(double(Pixel - Header) / PlotWidth(Geo), 0.0, 1.0) * Duration;
		if (!bFree && Ms < Duration)
		{
			Ms = FMath::RoundToDouble(Ms * FrameRate / 1000.0) * 1000.0 / FrameRate;
		}
		return int32(FMath::Min<int64>(FMath::RoundToInt64(Ms), Duration));
	}

	int32 SDskTimeline::OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
		int32 Layer, const FWidgetStyle&, bool) const
	{
		const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));
		const auto Font = FCoreStyle::GetDefaultFontStyle("Regular", 9);
		const auto Size = Geo.GetLocalSize();
		auto Box = [&](int32 Z, float Left, float Top, float W, float H, FLinearColor Color)
		{
			FSlateDrawElement::MakeBox(Out, Layer + Z, Geo.ToPaintGeometry(FVector2D(W, H),
				FSlateLayoutTransform(FVector2D(Left, Top))), White, ESlateDrawEffect::None, Color);
		};
		auto Label = [&](float Left, float Top, const FString& Value, FLinearColor Color = FLinearColor::White)
		{
			FSlateDrawElement::MakeText(Out, Layer + 5, Geo.ToPaintGeometry(FVector2D(Size.X, RowHeight),
				FSlateLayoutTransform(FVector2D(Left, Top))), Value, Font, ESlateDrawEffect::None, Color);
		};
		Box(0, 0, 0, Size.X, Size.Y, FLinearColor(0.015f, 0.018f, 0.025f));
		if (Duration <= 0) { Label(8, 6, TEXT("No timed action selected")); return Layer + 5; }
		Label(6, 5, FString::Printf(TEXT("%d ms / %d"), CursorMs, Duration));
		const int32 Count = FMath::Clamp(FMath::FloorToInt(PlotWidth(Geo) / 62.f), 1, 48);
		for (int32 I = 0; I <= Count; ++I)
		{
			const int32 Time = int32(int64(Duration) * I / Count);
			const float At = X(Geo, Time);
			Box(2, At, 0, 1, Size.Y, FLinearColor(0.09f, 0.1f, 0.12f));
			Label(At - 9, 1, FString::FromInt(Time), FLinearColor(0.6f, 0.65f, 0.72f));
		}
		for (const auto& Pair : Markers)
		{
			const float At = X(Geo, Pair.Value);
			Box(2, At, 26, 1, Size.Y - 26, FLinearColor(0.42f, 0.23f, 0.08f));
			Label(At, 17, Pair.Key.ToString(), FLinearColor(1.f, 0.65f, 0.34f));
		}
		for (int32 I = 0; I < Rows.Num(); ++I)
		{
			const auto& Clip = Rows[I];
			const float Y = Ruler + I * RowHeight;
			const bool bRange = Clip.EndMs != INDEX_NONE;
			const int32 Start = Clip.StartMs + (I == Drag && !bTrim ? Offset : 0);
			const int32 End = Clip.EndMs + (I == Drag ? Offset : 0);
			const float Left = X(Geo, Start);
			const float W = bRange ? FMath::Max(3.f, X(Geo, End) - Left) : 7.f;
			Box(1, 0, Y, Size.X, RowHeight - 1, Clip.StableId == Selected ?
				FLinearColor(0.08f, 0.11f, 0.16f) : FLinearColor(0.028f, 0.034f, 0.047f));
			Label(6, Y + 4, (Clip.Track.ToString() + TEXT(" / ") + Clip.Verb.ToString()).Left(20));
			const bool bActive = Start <= CursorMs && (bRange ? CursorMs < End : Start == CursorMs);
			const auto Tint = Clip.bPresentation ? FLinearColor(0.34f, 0.16f, 0.53f) :
				Clip.Track == TEXT("hit") ? FLinearColor(0.58f, 0.13f, 0.085f) : FLinearColor(0.025f, 0.26f, 0.34f);
			Box(3, Left, Y + 2, W, RowHeight - 5, Tint * (bActive ? 1.7f : 1.f));
			if (bRange) { Box(4, Left + W - 3, Y + 2, 3, RowHeight - 5, FLinearColor(0.63f, 0.75f, 0.9f)); }
			Label(Left + (bRange ? 5 : 10), Y + 4, I == Drag && Offset ?
				FString::FromInt(bTrim ? End : Start) + TEXT(" ms") : Clip.Arguments.Left(30));
		}
		Box(6, X(Geo, CursorMs), 0, 1.5f, Size.Y, FLinearColor(1.f, 0.69f, 0.18f));
		return Layer + 6;
	}

	FReply SDskTimeline::OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (!Duration || Event.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
		const auto Point = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		const int32 I = FMath::FloorToInt((Point.Y - Ruler) / RowHeight);
		Drag = INDEX_NONE;
		Offset = 0;
		Anchor = ToTime(Geo, Point.X, Event.IsShiftDown());
		if (Rows.IsValidIndex(I))
		{
			const auto& Clip = Rows[I];
			const float Left = X(Geo, Clip.StartMs);
			const float Right = Clip.EndMs < 0 ? Left + 7 : X(Geo, Clip.EndMs);
			if (Point.X < Header || (Point.X >= Left - 3 && Point.X <= Right + 3))
			{
				Selected = Clip.StableId;
				if (Point.X >= Header)
				{
					Drag = I;
					bTrim = Clip.EndMs >= 0 && Point.X >= Right - 6;
				}
				Invalidate(EInvalidateWidgetReason::Paint);
				if (Drag == INDEX_NONE) { if (OnPick) { OnPick(Selected); } return FReply::Handled(); }
				return FReply::Handled().CaptureMouse(SharedThis(this));
			}
		}
		if (OnSeek) { OnSeek(Anchor); }
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}

	FReply SDskTimeline::OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (!HasMouseCapture()) { return FReply::Unhandled(); }
		const int32 Now = ToTime(Geo, Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()).X, Event.IsShiftDown());
		if (Rows.IsValidIndex(Drag))
		{
			const auto& Clip = Rows[Drag];
			const int32 End = Clip.EndMs < 0 ? Clip.StartMs : Clip.EndMs;
			Offset = FMath::Clamp(Now - Anchor, bTrim ? Clip.StartMs + 1 - End : -Clip.StartMs, Duration - End);
			Invalidate(EInvalidateWidgetReason::Paint);
		}
		else if (OnSeek) { OnSeek(Now); }
		return FReply::Handled();
	}

	FReply SDskTimeline::OnMouseButtonUp(const FGeometry&, const FPointerEvent& Event)
	{
		if (!HasMouseCapture() || Event.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
		if (Rows.IsValidIndex(Drag))
		{
			const auto Clip = Rows[Drag];
			Drag = INDEX_NONE;
			if (Offset && OnCommit)
			{
				OnCommit(Clip.StableId, bTrim ? Clip.StartMs : Clip.StartMs + Offset, Clip.EndMs < 0 ? INDEX_NONE : Clip.EndMs + Offset);
			}
			else if (OnPick) { OnPick(Clip.StableId); }
		}
		return FReply::Handled().ReleaseMouseCapture();
	}

	void SDskTimeline::OnMouseCaptureLost(const FCaptureLostEvent&)
	{
		Drag = INDEX_NONE;
		Invalidate(EInvalidateWidgetReason::Paint);
	}
}
