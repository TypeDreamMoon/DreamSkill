// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskIcons.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::DreamSkill::Editor::Studio
{
	// Keep theme references linked. The white mask only supplies geometry for tinted panels.
	inline const FSlateRoundedBoxBrush Round(FLinearColor::White, 4.f);

	inline FSlateColor Tint(FName Track)
	{
		if (Track == TEXT("anim")) { return FStyleColors::AccentBlue; }
		if (Track == TEXT("hit")) { return FStyleColors::AccentRed; }
		if (Track == TEXT("vfx")) { return FStyleColors::AccentPurple; }
		if (Track == TEXT("audio")) { return FStyleColors::AccentPink; }
		if (Track == TEXT("cancel")) { return FStyleColors::AccentOrange; }
		return FStyleColors::AccentGreen;
	}

	inline FSlateFontInfo Font(int32 Size = 10, bool Bold = false)
	{
		return FCoreStyle::GetDefaultFontStyle(Bold ? "Bold" : "Regular", Size);
	}

	inline TSharedRef<STextBlock> Label(FString Value, FSlateColor Color = FStyleColors::ForegroundHeader, int32 Size = 10, bool Bold = false)
	{
		return SNew(STextBlock).Text(FText::FromString(Value)).ColorAndOpacity(Color).Font(Font(Size, Bold))
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis);
	}

	inline TSharedRef<SWidget> Surface(FSlateColor Color, TSharedRef<SWidget> Content, FMargin Pad = 0.f, bool Rounded = false)
	{
		return SNew(SBorder).BorderImage(Rounded ? &Round : FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox")))
			.BorderBackgroundColor(Color).Padding(Pad).Clipping(EWidgetClipping::ClipToBounds)[Content];
	}

	inline TSharedRef<SWidget> Icon(FName Name, FSlateColor Color = FStyleColors::Foreground, float Size = 15.f)
	{
		return SNew(SBox).WidthOverride(Size).HeightOverride(Size)
			[SNew(SImage).Image(FAppStyle::GetBrush(Name)).ColorAndOpacity(Color)];
	}

	inline TSharedRef<SWidget> Glyph(FName Name, FSlateColor Color = FStyleColors::Foreground, float Size = 16.f)
	{
		return SNew(SBox).WidthOverride(Size).HeightOverride(Size)
			[SNew(SImage).Image(Icons::Brush(Name)).ColorAndOpacity(Color)];
	}

	inline const FButtonStyle& Flat()
	{
		static const FButtonStyle Style = FButtonStyle()
			.SetNormal(FSlateNoResource()).SetHovered(FSlateRoundedBoxBrush(FStyleColors::Hover, 4.f))
			.SetPressed(FSlateRoundedBoxBrush(FStyleColors::SelectInactive, 4.f)).SetNormalPadding(0.f).SetPressedPadding(0.f);
		return Style;
	}

	inline TSharedRef<SButton> Click(TSharedRef<SWidget> Content, TFunction<void()> Action, FString Tip = {}, FMargin Pad = 0.f)
	{
		return SNew(SButton).ButtonStyle(&Flat()).ContentPadding(Pad).ToolTipText(FText::FromString(Tip))
			.VAlign(VAlign_Center).HAlign(HAlign_Fill).Clipping(EWidgetClipping::ClipToBounds)
			.OnClicked_Lambda([Action = MoveTemp(Action)] { Action(); return FReply::Handled(); })[Content];
	}

	inline TSharedRef<SButton> Tool(FName Glyph, FString Title, TFunction<void()> Action, FString Tip = {}, FSlateColor Color = FStyleColors::ForegroundHeader)
	{
		auto Row = SNew(SHorizontalBox);
		if (!Glyph.IsNone()) { Row->AddSlot().AutoWidth().VAlign(VAlign_Center)[Icon(Glyph, Color)]; }
		if (!Title.IsEmpty())
		{
			Row->AddSlot().AutoWidth().Padding(Glyph.IsNone() ? 0 : 6, 0, 0, 0).VAlign(VAlign_Center)[Label(Title, Color)];
		}
		return Click(Row, MoveTemp(Action), Tip, FMargin(8, 5));
	}
}
