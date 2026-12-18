// Copyright DreamMoon. All Rights Reserved.

#include "SDskTimeline.h"
#include "DskSlate.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Framework/Application/SlateApplication.h"
#include "Animation/AnimSequence.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

namespace UE::DreamSkill::Editor
{
	static constexpr float Header = 166.f, Ruler = 43.f, RowHeight = 28.f;

	void SDskTimeline::Populate(const FDreamSkillAction* Action, int32 Rate)
	{
		HoverMs = INDEX_NONE;
		Selected.Invalidate();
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
		Width = FMath::Clamp(FMath::Max(Width, float(GetCachedGeometry().GetLocalSize().X)) * Factor, 480.f, 8000.f);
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
		if (bSnap && !bFree && Ms < Duration)
		{
			Ms = FMath::RoundToDouble(Ms * FrameRate / 1000.0) * 1000.0 / FrameRate;
		}
		return int32(FMath::Min<int64>(FMath::RoundToInt64(Ms), Duration));
	}

	int32 SDskTimeline::OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
		int32 Layer, const FWidgetStyle& Style, bool) const
	{
		const auto* White = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));
		const auto Size = Geo.GetLocalSize();
		auto Box = [&](int32 Z, float Left, float Top, float W, float H, FSlateColor Color, bool Round = false)
		{
			FSlateDrawElement::MakeBox(Out, Layer + Z, Geo.ToPaintGeometry(FVector2f(W, H),
				FSlateLayoutTransform(FVector2f(Left, Top))), Round ? &Studio::Round : White, ESlateDrawEffect::None, Color.GetColor(Style));
		};
		auto Label = [&](float Left, float Top, const FString& Value, FSlateColor Color, bool Bold = false)
		{
			FSlateDrawElement::MakeText(Out, Layer + 5, Geo.ToPaintGeometry(FVector2f(Size.X, RowHeight),
				FSlateLayoutTransform(FVector2f(Left, Top))), Value, Studio::Font(9, Bold), ESlateDrawEffect::None, Color.GetColor(Style));
		};
		Box(0, 0, 0, Size.X, Size.Y, FStyleColors::Background);
		if (Duration <= 0)
		{
			Label(16, 14, TEXT("选择一个有时长的动作以查看轨道"), FStyleColors::Foreground);
			return Layer + 5;
		}
		Box(1, 0, 0, Size.X, Ruler - 1, FStyleColors::Panel);
		Label(14, 6, FString::Printf(TEXT("%d 条轨道"), Rows.Num()), FStyleColors::ForegroundHeader, true);
		Label(14, 23, FString::Printf(TEXT("%d fps     /     %d ms"), FrameRate, Duration), FStyleColors::Foreground);
		// Use integral, evenly spaced ticks at every zoom level.
		const double Ideal = double(Duration) * 70 / PlotWidth(Geo);
		int32 Step = 1;
		while (Step < Ideal && Step < 1000000000) { Step *= 10; }
		if (Step / 5 >= Ideal) { Step /= 5; }
		else if (Step / 2 >= Ideal) { Step /= 2; }
		for (int64 T = 0; T <= Duration; T += Step)
		{
			const float At = X(Geo, int32(T));
			Box(2, At, 17, 1, Size.Y - 17, FStyleColors::Secondary);
			const float Spacing = PlotWidth(Geo) * double(Step) / Duration;
			for (int32 K = 1; K < 5 && At + Spacing * K / 5 < X(Geo, Duration); ++K)
			{
				Box(2, At + Spacing * K / 5, 17, 1, 4, FStyleColors::Secondary);
			}
			Label(At - 4, 1, FString::FromInt(int32(T)), FStyleColors::Foreground);
		}
		TArray<FName> Pins;
		Markers.GetKeys(Pins);
		Pins.Sort([this](FName A, FName B) { return Markers[A] < Markers[B]; });
		float Reserved = Header;
		for (FName Pin : Pins)
		{
			const float At = X(Geo, Markers[Pin]);
			Box(2, At, 27, 1, Size.Y - 27, FMath::Lerp(FStyleColors::Panel.GetColor(Style), FStyleColors::AccentOrange.GetColor(Style), 0.2f));
			Box(3, At - 2, 29, 5, 5, FStyleColors::AccentOrange);
			if (At >= Reserved)
			{
				Label(At + 6, 23, Pin.ToString(), FStyleColors::AccentOrange);
				Reserved = At + Pin.ToString().Len() * 8 + 14;
			}
		}
		for (int32 I = 0; I < Rows.Num(); ++I)
		{
			const auto& Clip = Rows[I];
			const float Y = Ruler + I * RowHeight;
			const bool bRange = Clip.EndMs != INDEX_NONE;
			const int32 Start = Clip.StartMs + (I == Drag && !bTrim ? Offset : 0);
			const int32 End = Clip.EndMs + (I == Drag ? Offset : 0);
			const float Left = X(Geo, Start);
			const float W = bRange ? FMath::Max(4.f, X(Geo, End) - Left) : 7.f;
			const bool bActive = Start <= CursorMs && (bRange ? CursorMs < End : Start == CursorMs);
			const bool bSelected = Clip.StableId == Selected;
			const auto Tint = Studio::Tint(Clip.Track);
			Box(1, 0, Y, Size.X, RowHeight - 1, bSelected ? FStyleColors::SelectParent : (I % 2 ? FStyleColors::Recessed : FStyleColors::Panel));
			Box(2, 0, Y, Header - 1, RowHeight - 1, bSelected ? FStyleColors::SelectInactive : FStyleColors::Header);
			FSlateDrawElement::MakeBox(Out, Layer + 3, Geo.ToPaintGeometry(FVector2f(16, 16),
				FSlateLayoutTransform(FVector2f(9, Y + 6))), Icons::Brush(Icons::Track(Clip.Track)), ESlateDrawEffect::None, Tint.GetColor(Style));
			Label(32, Y + 6, Clip.Track.ToString().Left(10), bSelected ? Tint : FStyleColors::ForegroundHeader, true);
			Label(99, Y + 6, Clip.Verb.ToString().Left(10), FStyleColors::Foreground);
			if (bRange)
			{
				if (bSelected) { Box(3, Left - 1, Y + 2, W + 2, RowHeight - 4, FStyleColors::ForegroundHeader, true); }
				Box(4, Left, Y + 3, W, RowHeight - 6, FMath::Lerp(FStyleColors::Background.GetColor(Style), Tint.GetColor(Style), bActive ? 0.30f : 0.15f), true);
				Box(5, Left + W - 4, Y + 8, 2, RowHeight - 16, Tint);
			}
			else
			{
				const float Mid = Y + RowHeight * 0.5f;
				FSlateDrawElement::MakeLines(Out, Layer + 4, Geo.ToPaintGeometry(),
					TArray<FVector2f>{{Left, Mid - 5}, {Left + 5, Mid}, {Left, Mid + 5}, {Left - 5, Mid}, {Left, Mid - 5}},
					ESlateDrawEffect::None, (bSelected ? FStyleColors::ForegroundHover : Tint).GetColor(Style), true, 2.5f);
			}
			const FString Info = I == Drag && Offset ? FString::FromInt(bTrim ? End : Start) + TEXT(" ms") : Clip.Arguments.Left(48);
			float TextX = bRange && W > Info.Len() * 7 + 18 ? Left + 8 : Left + W + 5;
			if (TextX + Info.Len() * 7 > Size.X) { TextX = FMath::Max(Header + 4, Left - 8 - Info.Len() * 7); }
			Label(TextX, Y + 6, Info, FStyleColors::ForegroundHover);
		}
		const int32 Needle = HoverMs >= 0 ? HoverMs : CursorMs;
		const auto NeedleColor = HoverMs >= 0 ? FStyleColors::AccentOrange : FStyleColors::AccentBlue;
		const float Head = X(Geo, Needle);
		Box(6, Head, 19, 1.5f, Size.Y - 19, NeedleColor);
		const FString Readout = FString::FromInt(Needle);
		const float TagWidth = Readout.Len() * 8 + 16;
		const float At = FMath::Clamp(Head - TagWidth / 2, Header - 5, float(Size.X) - TagWidth);
		Box(7, At, 0, TagWidth, 20, NeedleColor, true);
		FSlateDrawElement::MakeText(Out, Layer + 8, Geo.ToPaintGeometry(FVector2f(TagWidth, 20),
			FSlateLayoutTransform(FVector2f(At + 8, 2))), Readout, Studio::Font(9, true), ESlateDrawEffect::None, FStyleColors::ForegroundInverted.GetColor(Style));
		return Layer + 8;
	}

	int32 SDskTimeline::DropTime(const FGeometry& Geo, const FPointerEvent& Event) const
	{
		const float Pixel = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()).X;
		return FMath::Min(Pixel < Header ? CursorMs : ToTime(Geo, Pixel, Event.IsShiftDown()), FMath::Max(0, Duration - 1));
	}

	FReply SDskTimeline::OnDragOver(const FGeometry& Geo, const FDragDropEvent& Event)
	{
		const auto Op = Event.GetOperationAs<FAssetDragDropOp>();
		if (!Op) { return FReply::Unhandled(); }
		const auto& Items = Op->GetAssets();
		const bool bSupported = Duration > 0 && Items.Num() == 1 && (Items[0].IsInstanceOf(UAnimSequence::StaticClass())
			|| Items[0].IsInstanceOf(UNiagaraSystem::StaticClass()) || Items[0].IsInstanceOf(USoundBase::StaticClass()));
		HoverMs = bSupported ? DropTime(Geo, Event) : INDEX_NONE;
		Op->SetCursorOverride(bSupported ? EMouseCursor::GrabHandClosed : EMouseCursor::SlashedCircle);
		Invalidate(EInvalidateWidgetReason::Paint);
		return FReply::Handled();
	}

	void SDskTimeline::OnDragLeave(const FDragDropEvent& Event)
	{
		HoverMs = INDEX_NONE;
		if (auto Op = Event.GetOperationAs<FAssetDragDropOp>()) { Op->SetCursorOverride(TOptional<EMouseCursor::Type>()); }
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	FReply SDskTimeline::OnDrop(const FGeometry& Geo, const FDragDropEvent& Event)
	{
		auto Op = Event.GetOperationAs<FAssetDragDropOp>();
		if (!Op) { return FReply::Unhandled(); }
		OnDragLeave(Event);
		if (Duration > 0 && Op->GetAssets().Num() == 1 && OnAsset)
		{
			OnAsset(Op->GetAssets()[0], DropTime(Geo, Event));
		}
		else if (OnError) { OnError(TEXT("请选中有时长的动作，每次只拖入一个资产。")); }
		return FReply::Handled();
	}

	FReply SDskTimeline::OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (Duration && OnMenu && Event.GetEffectingButton() == EKeys::RightMouseButton)
		{
			const int32 At = DropTime(Geo, Event);
			if (OnSeek) { OnSeek(At); }
			FSlateApplication::Get().PushMenu(SharedThis(this), FWidgetPath(), OnMenu(At), Event.GetScreenSpacePosition(),
				FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
			return FReply::Handled();
		}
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
			const float Right = Clip.EndMs < 0 ? Left + 5 : X(Geo, Clip.EndMs);
			if (Point.X < Header || (Point.X >= Left - 6 && Point.X <= Right + 3))
			{
				Selected = Clip.StableId;
				if (Point.X >= Header)
				{
					Drag = I;
					bTrim = Clip.EndMs >= 0 && Point.X >= Right - 6;
				}
				Invalidate(EInvalidateWidgetReason::Paint);
				if (Drag == INDEX_NONE) { if (OnPick) { OnPick(Selected); } return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::Mouse); }
				return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::Mouse).CaptureMouse(SharedThis(this));
			}
		}
		if (OnSeek) { OnSeek(Anchor); }
		return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::Mouse).CaptureMouse(SharedThis(this));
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
