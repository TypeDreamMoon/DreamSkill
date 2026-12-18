// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::DreamSkill::Editor::Studio
{
	inline FLinearColor RGB(uint32 Hex)
	{
		return FLinearColor::FromSRGBColor(FColor(uint8(Hex >> 16), uint8(Hex >> 8), uint8(Hex)));
	}
	inline const auto Base = RGB(0x10131a), Panel = RGB(0x191d26), Bar = RGB(0x222733), Line = RGB(0x333b4a);
	inline const auto Ink = RGB(0xe9eef7), Dim = RGB(0x9baabe), Mint = RGB(0x60e0ce), Focus = RGB(0x1b3c40);
	inline const auto Amber = RGB(0xffc276), Coral = RGB(0xff8b83), Blue = RGB(0x8ab8ff), Lilac = RGB(0xc2a0ff);
	inline const FSlateRoundedBoxBrush Round(FLinearColor::White, 4.f);

	inline FLinearColor Tint(FName Track)
	{
		if (Track == TEXT("anim")) { return Blue; }
		if (Track == TEXT("hit")) { return Coral; }
		if (Track == TEXT("vfx")) { return Lilac; }
		if (Track == TEXT("audio")) { return RGB(0xf49fd3); }
		if (Track == TEXT("cancel")) { return Amber; }
		return Mint;
	}

	inline FSlateFontInfo Font(int32 Size = 10, bool Bold = false)
	{
		return FCoreStyle::GetDefaultFontStyle(Bold ? "Bold" : "Regular", Size);
	}

	inline TSharedRef<STextBlock> Label(FString Value, FLinearColor Color = Ink, int32 Size = 10, bool Bold = false)
	{
		return SNew(STextBlock).Text(FText::FromString(Value)).ColorAndOpacity(Color).Font(Font(Size, Bold))
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis);
	}

	inline TSharedRef<SWidget> Surface(FLinearColor Color, TSharedRef<SWidget> Content, FMargin Pad = 0.f, bool Rounded = false)
	{
		return SNew(SBorder).BorderImage(Rounded ? &Round : FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox")))
			.BorderBackgroundColor(Color).Padding(Pad).Clipping(EWidgetClipping::ClipToBounds)[Content];
	}

	inline TSharedRef<SWidget> Icon(FName Name, FLinearColor Color = Dim, float Size = 15.f)
	{
		return SNew(SBox).WidthOverride(Size).HeightOverride(Size)
			[SNew(SImage).Image(FAppStyle::GetBrush(Name)).ColorAndOpacity(Color)];
	}

	inline const FButtonStyle& Flat()
	{
		static const FButtonStyle Style = FButtonStyle()
			.SetNormal(FSlateNoResource()).SetHovered(FSlateRoundedBoxBrush(Line, 4.f))
			.SetPressed(FSlateRoundedBoxBrush(Focus, 4.f)).SetNormalPadding(0.f).SetPressedPadding(0.f);
		return Style;
	}

	inline TSharedRef<SButton> Click(TSharedRef<SWidget> Content, TFunction<void()> Action, FString Tip = {}, FMargin Pad = 0.f)
	{
		return SNew(SButton).ButtonStyle(&Flat()).ContentPadding(Pad).ToolTipText(FText::FromString(Tip))
			.VAlign(VAlign_Center).HAlign(HAlign_Fill).Clipping(EWidgetClipping::ClipToBounds)
			.OnClicked_Lambda([Action = MoveTemp(Action)] { Action(); return FReply::Handled(); })[Content];
	}

	inline TSharedRef<SButton> Tool(FName Glyph, FString Title, TFunction<void()> Action, FString Tip = {}, FLinearColor Color = Ink)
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
