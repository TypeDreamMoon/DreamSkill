// Copyright DreamMoon. All Rights Reserved.

#include "SDskGraph.h"
#include "DskSlate.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"

namespace UE::DreamSkill::Editor
{
	FVector2f SDskGraph::Pin(int32 Index, bool bOutput) const
	{
		return Cards[Index].Pos + FVector2f(bOutput ? W : 0.f, H * 0.5f);
	}

	// Drawing and picking use exactly the same sampled path. Return edges go around the cards.
	TArray<FVector2f> SDskGraph::Path(const FWire& Wire) const
	{
		const FVector2f A = Pin(Wire.From, true), B = Pin(Wire.To, false);
		const float Gap = B.X - A.X;
		if (Gap < 40 || (Gap > 300 && FMath::Abs(A.Y - B.Y) < H))
		{
			const float Y = FMath::Min(A.Y, B.Y) - H - 12 - Wire.Lane * 32;
			return {A, A + FVector2f(22, 0), {A.X + 26, Y + 5}, {A.X + 21, Y}, {(A.X + B.X) / 2, Y},
				{B.X - 21, Y}, {B.X - 26, Y + 5}, B - FVector2f(22, 0), B};
		}
		TArray<FVector2f> Points;
		Points.Reserve(25);
		const FVector2f P = A + FVector2f(Gap * 0.55f, Wire.Lane * 44);
		const FVector2f Q = B + FVector2f(-Gap * 0.55f, Wire.Lane * 44);
		for (int32 I = 0; I <= 24; ++I)
		{
			const float T = I / 24.f, S = 1 - T;
			Points.Add(A * (S*S*S) + P * (3*S*S*T) + Q * (3*S*T*T) + B * (T*T*T));
		}
		return Points;
	}

	int32 SDskGraph::CardAt(FVector2f Point) const
	{
		const float Radius = FMath::Max(8.f, 6.f / Scale);
		for (int32 I = Cards.Num() - 1; I >= 0; --I)
		{
			const FVector2f Delta = Point - Cards[I].Pos;
			if ((Delta.X >= 0 && Delta.X <= W && Delta.Y >= 0 && Delta.Y <= H)
				|| (Point - Pin(I, true)).Size() <= Radius || (Point - Pin(I, false)).Size() <= Radius) { return I; }
		}
		return INDEX_NONE;
	}

	int32 SDskGraph::WireAt(FVector2f Point) const
	{
		float Best = 7.f / Scale;
		int32 Found = INDEX_NONE;
		for (int32 I = Wires.Num() - 1; I >= 0; --I)
		{
			const auto Points = Path(Wires[I]);
			const auto Mid = Point - Points[Points.Num() / 2];
			const auto& Wire = Wires[I];
			const bool bVisible = !bGlobal || Wires.Num() < 12 || Wire.Id == Attempt || Cards[Wire.From].State == Selected || Cards[Wire.To].State == Selected;
			const float Radius = !bGlobal && H > 40 && Wire.Lane == 0 ? 20.f : 12.f;
			if (bVisible && Scale >= 0.5f && FMath::Abs(Mid.X) <= 55 && FMath::Abs(Mid.Y) <= Radius) { return I; }
			for (int32 J = 1; J < Points.Num(); ++J)
			{
				const auto A = Points[J - 1], D = Points[J] - A;
				const float T = FMath::Clamp(FVector2f::DotProduct(Point - A, D) / FMath::Max(0.001f, D.SizeSquared()), 0.f, 1.f);
				const float Dist = (Point - (A + D * T)).Size();
				if (Dist < Best) { Best = Dist; Found = I; }
			}
		}
		return Found;
	}

	int32 SDskGraph::OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& ClipRect, FSlateWindowElementList& Out,
		int32 Layer, const FWidgetStyle& Style, bool bEnabled) const
	{
		const auto* White = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));
		const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const FVector2f Bounds(Geo.GetLocalSize());
		auto Box = [&](int32 Z, FVector2f At, FVector2f Extent, FSlateColor Color, const FSlateBrush* Brush = &Studio::Round)
		{
			FSlateDrawElement::MakeBox(Out, Layer + Z, Geo.ToPaintGeometry(Extent, FSlateLayoutTransform(At)),
				Brush, ESlateDrawEffect::None, Color.GetColor(Style));
		};
		auto Line = [&](int32 Z, TArray<FVector2f> Points, FSlateColor Color, float Width)
		{
			FSlateDrawElement::MakeLines(Out, Layer + Z, Geo.ToPaintGeometry(), MoveTemp(Points), ESlateDrawEffect::None,
				Color.GetColor(Style), true, Width);
		};
		auto Label = [&](int32 Z, FVector2f Center, float Limit, FString Value, int32 Points, FSlateColor Color, bool Bold = false)
		{
			const auto Font = Studio::Font(FMath::Max(7, FMath::RoundToInt(Points * Scale)), Bold);
			if (Measure->Measure(Value, Font).X > Limit)
			{
				int32 Count = FMath::Min(32, Value.Len());
				while (Count > 0 && Measure->Measure(Value.Left(Count) + TEXT("…"), Font).X > Limit) { --Count; }
				Value = Value.Left(Count) + TEXT("…");
			}
			const FVector2f Extent(Measure->Measure(Value, Font));
			FSlateDrawElement::MakeText(Out, Layer + Z, Geo.ToPaintGeometry(Extent, FSlateLayoutTransform(Center - Extent * 0.5f)),
				Value, Font, ESlateDrawEffect::None, Color.GetColor(Style));
		};
		Box(0, {}, Bounds, FStyleColors::Background, White);
		float Pitch = 24 * Scale;
		while (Pitch < 16) { Pitch *= 2; }
		for (float X = FMath::Fmod(Pan.X, Pitch); X < Bounds.X; X += Pitch)
		{
			Box(1, {X, 0}, {1, Bounds.Y}, FStyleColors::Recessed, White);
		}
		for (float Y = FMath::Fmod(Pan.Y, Pitch); Y < Bounds.Y; Y += Pitch)
		{
			Box(1, {0, Y}, {Bounds.X, 1}, FStyleColors::Recessed, White);
		}
		if (Cards.IsEmpty()) { Label(2, Bounds * 0.5f, Bounds.X - 10, TEXT("打开并校验技能集以查看状态图"), 10, FStyleColors::Foreground); }
		for (int32 I = 0; I < Wires.Num(); ++I)
		{
			const auto& Wire = Wires[I];
			auto Points = Path(Wire);
			for (auto& Point : Points) { Point = Screen(Point); }
			const bool bReplay = Attempt == Wire.Id;
			const bool bActive = bReplay || I == HoverWire;
			const bool bRelated = Cards[Wire.From].State == Selected || Cards[Wire.To].State == Selected;
			const FSlateColor Color = bReplay ? FStyleColors::AccentOrange : I == HoverWire ? FStyleColors::ForegroundHover :
				bRelated ? FStyleColors::AccentBlue : FStyleColors::Hover2;
			const FVector2f Mid = Points[Points.Num() / 2], Tip = Points.Last() - FVector2f(7, 0) * Scale;
			Line(bActive ? 3 : 2, MoveTemp(Points), Color, bActive ? 3.f : bRelated ? 1.8f : 1.3f);
			Line(3, {Tip - FVector2f(6, 4)*Scale, Tip, Tip - FVector2f(6, -4)*Scale}, Color, 2);
			if (Scale >= 0.5f && (bActive || !bGlobal || bRelated || Wires.Num() < 12))
			{
				const int32 Z = bActive ? 7 : 4;
				const bool bDetailed = !bGlobal && H > 40 && Wire.Lane == 0;
				const FVector2f Radius(55, bDetailed ? 20 : 10);
				Box(Z, Mid - Radius*Scale, Radius*(2*Scale), bActive ? Color : FStyleColors::Hover2);
				const auto Inner = Radius - FVector2f(1);
				Box(Z+1, Mid - Inner*Scale, Inner*(2*Scale), FStyleColors::Panel);
				const FVector2f Offset(0, bDetailed ? 8*Scale : 0);
				if (bDetailed) { Label(Z+2, Mid - Offset, 101*Scale, Wire.Name, 9, Color, true); }
				Label(Z+2, Mid + Offset, 101*Scale, H <= 40 ? Wire.Name : Wire.Label, bDetailed ? 8 : 9, bActive ? Color : FStyleColors::ForegroundHeader);
			}
		}
		if (Gesture == EGesture::Connect && Cards.IsValidIndex(Drag))
		{
			const FVector2f Start = Screen(Pin(Drag, true));
			const FVector2f End = Hover == INDEX_NONE ? Cursor : Screen(Pin(Hover, false));
			Line(10, {Start, Start + FVector2f(18, 0), End - FVector2f(18, 0), End}, FStyleColors::AccentGreen, 2.5f);
		}
		for (int32 I = 0; I < Cards.Num(); ++I)
		{
			const auto& Card = Cards[I];
			const bool bSelected = Card.State == Selected;
			const bool bDrop = Gesture == EGesture::Connect && I == Hover;
			const FSlateColor Accent = bDrop ? FStyleColors::AccentGreen : bSelected ? FStyleColors::AccentBlue :
				Card.bHost ? FStyleColors::AccentPurple : FStyleColors::AccentGreen;
			const FVector2f At = Screen(Card.Pos), Extent = FVector2f(W, H) * Scale;
			Box(11, At + FVector2f(1, 3), Extent, FStyleColors::WindowBorder);
			Box(12, At, Extent, bSelected || bDrop ? Accent : Hover == I ? FStyleColors::Foreground : FStyleColors::Hover2);
			const float Border = bSelected || bDrop ? 2.f : 1.f;
			Box(13, At + FVector2f(Border), Extent - FVector2f(2 * Border), FStyleColors::Panel);
			Box(14, At + FVector2f(Border), FVector2f(Extent.X - 2 * Border, 30 * Scale),
				bSelected ? FStyleColors::SelectInactive : FStyleColors::Header);
			if (Scale >= 0.44f)
			{
				if (const auto* Brush = Icons::Brush(Card.bHost ? TEXT("Graph") : TEXT("Action")))
				{
					Box(15, At + FVector2f(10, 9)*Scale, FVector2f(15)*Scale, Accent, Brush);
				}
				Label(15, At + FVector2f(82, 16)*Scale, 108*Scale, Card.State.ToString(), 10, FStyleColors::ForegroundHeader, true);
				if (H > 40 && Scale >= 0.58f) { Label(15, At + FVector2f(74, 47)*Scale, 126*Scale, Card.Detail, 9, FStyleColors::Foreground); }
			}
			else if (Scale >= 0.2f)
			{
				FString Slot, Action;
				const FString Name = Card.State.ToString();
				const bool bAction = Name.Split(TEXT("."), &Slot, &Action);
				Label(15, At + Extent * 0.5f, Extent.X - 5, bAction ? Action : Name, 9, FStyleColors::ForegroundHeader, true);
			}
			for (bool bOut : {false, true})
			{
				if (bOut && (Card.State == TEXT("Dead") || Card.State == TEXT("End"))) { continue; }
				const FVector2f P = Screen(Pin(I, bOut));
				const float R = FMath::Max(3.f, 5.5f * Scale);
				Box(16, P - FVector2f(R), FVector2f(2*R), Accent);
				if (!bOut) { Box(17, P - FVector2f(R*0.55f), FVector2f(R*1.1f), FStyleColors::Panel); }
			}
		}
		return SCompoundWidget::OnPaint(Args, Geo, ClipRect, Out, Layer + 18, Style, bEnabled);
	}
}
