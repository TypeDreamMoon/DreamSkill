// Copyright DreamMoon. All Rights Reserved.

#include "SDskRegisteredTracks.h"
#include "DskSlate.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"

namespace UE::DreamSkill::Editor
{
	void SDskRegisteredLanes::Construct(const FArguments&)
	{
		SetClipping(EWidgetClipping::ClipToBounds);
		SetToolTipText(INVTEXT("点击名称定位起点和属性。拖动时间标尺，查看选中轨道的预览输出。"));
	}

	FVector2D SDskRegisteredLanes::ComputeDesiredSize(float) const
	{
		return FVector2D(390, Ruler + RowHeight * FMath::Max(1, Rows.Num()));
	}

	int32 SDskRegisteredLanes::TimeAt(const FGeometry& Geo, float X) const
	{
		const double Width = FMath::Max(1., double(Geo.GetLocalSize().X) - Left - Right);
		return int32(FMath::RoundToInt64(FMath::Clamp((X - Left) / Width, 0., 1.) * Duration));
	}

	FReply SDskRegisteredLanes::OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (Event.GetEffectingButton() != EKeys::LeftMouseButton || !OnPick || Duration <= 0) { return FReply::Unhandled(); }
		const FVector2f Point(Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()));
		const int32 Index = FMath::FloorToInt((Point.Y - Ruler) / RowHeight);
		if (Point.X < Left)
		{
			if (Rows.IsValidIndex(Index)) { OnPick(Rows[Index].Id, Rows[Index].StartMs); }
			return FReply::Handled();
		}
		OnPick(Rows.IsValidIndex(Index) ? Rows[Index].Id : NAME_None, TimeAt(Geo, Point.X));
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}

	FReply SDskRegisteredLanes::OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (!HasMouseCapture() || !OnPick) { return FReply::Unhandled(); }
		OnPick(NAME_None, TimeAt(Geo, Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()).X));
		return FReply::Handled();
	}

	FReply SDskRegisteredLanes::OnMouseButtonUp(const FGeometry&, const FPointerEvent& Event)
	{
		return Event.GetEffectingButton() == EKeys::LeftMouseButton ? FReply::Handled().ReleaseMouseCapture() : FReply::Unhandled();
	}

	int32 SDskRegisteredLanes::OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
		int32 Layer, const FWidgetStyle& Style, bool) const
	{
		const float Width = Geo.GetLocalSize().X;
		const float Range = FMath::Max(Width - Left - Right, 1.f);
		auto X = [this, Range](int32 Ms) { return Left + Range * (float(Ms) / FMath::Max(1, Duration)); };
		auto Box = [&](int32 Z, float Px, float Py, float W, float H, FSlateColor Color, float Opacity = 1.f)
		{
			FSlateDrawElement::MakeBox(Out, Layer + Z, Geo.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(Px, Py))),
				FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox")), ESlateDrawEffect::None, Color.GetColor(Style).CopyWithNewOpacity(Opacity));
		};
		auto Label = [&](float Px, float Py, FString Text, FSlateColor Color, bool Bold = false)
		{
			FSlateDrawElement::MakeText(Out, Layer + 3, Geo.ToPaintGeometry(FVector2f(Width, RowHeight), FSlateLayoutTransform(FVector2f(Px, Py))),
				Text, Studio::Font(9, Bold), ESlateDrawEffect::None, Color.GetColor(Style));
		};
		Label(8, 5, TEXT("动作时间  /  ms"), FStyleColors::Foreground);
		if (Duration <= 0 || Rows.IsEmpty())
		{
			Label(8, 35, Duration <= 0 ? TEXT("请选择有时长的动作。") : TEXT("从左侧选择类型，填写属性后创建轨道。"), FStyleColors::Foreground);
			return Layer + 3;
		}
		const float Height = Ruler + Rows.Num() * RowHeight;
		const int32 Steps = FMath::Clamp(int32(Range / 75.f), 2, 12);
		for (int32 I = 0; I <= Steps; ++I)
		{
			const int32 Ms = int32(int64(Duration) * I / Steps);
			Label(X(Ms) - (I == Steps ? 28.f : 0.f), 5, FString::FromInt(Ms), FStyleColors::Foreground);
			Box(1, X(Ms), Ruler - 4, 1, Height - Ruler + 4, FStyleColors::Secondary);
		}
		auto Short = [](FString S) { return S.Len() > 16 ? S.Left(15) + TEXT("…") : S; };
		for (int32 I = 0; I < Rows.Num(); ++I)
		{
			const auto& Row = Rows[I];
			const float Top = Ruler + RowHeight * I;
			const float Start = X(Row.StartMs), End = X(Row.EndMs);
			const bool Picked = Row.Id == Selected;
			const auto Tint = Picked ? FStyleColors::AccentBlue : FStyleColors::AccentPurple;
			Box(0, 0, Top, Width, RowHeight - 1, Picked ? FStyleColors::SelectParent : FStyleColors::Panel);
			Label(8, Top + 3, Short(Row.Id.ToString()), FStyleColors::ForegroundHeader, Picked);
			Label(8, Top + 19, Short(Row.Type.ToString()) + FString::Printf(TEXT(" v%d"), Row.Version), FStyleColors::Foreground);
			Box(2, Start, Top + 6, FMath::Max(1.f, End - Start), RowHeight - 12, Tint,
				Time >= Row.StartMs && Time < Row.EndMs ? .48f : .2f);
			Box(2, Start, Top + 6, 2, RowHeight - 12, Tint);
			if (End - Start > 114.f)
			{
				Label(Start + 8, Top + 12, FString::Printf(TEXT("%d – %d ms"), Row.StartMs, Row.EndMs), FStyleColors::ForegroundHeader);
			}
		}
		Box(4, X(Time), Ruler - 4, 1.5f, Height - Ruler + 4, FStyleColors::AccentOrange);
		return Layer + 4;
	}
}
