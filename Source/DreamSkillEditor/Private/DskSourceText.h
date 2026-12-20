// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillSource.h"
#include "Framework/Text/PlainTextLayoutMarshaller.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Framework/Text/SlateTextRun.h"
#include "Styling/StyleColors.h"

namespace UE::DreamSkill::Editor
{
	/** Decorate the original text. Tokens may carry decoded strings, never put those into the buffer. */
	class FSourceText final : public FPlainTextLayoutMarshaller
	{
	public:
		virtual bool RequiresLiveUpdate() const override { return true; }

		virtual void SetText(const FString& Source, FTextLayout& Layout) override
		{
			TArray<Lang::FToken> Tokens;
			TArray<Lang::FDiagnostic> Ignored;
			Lang::Tokenize(Source, Tokens, Ignored);
			TArray<FTextRange> Lines;
			FTextRange::CalculateLineRangesFromString(Source, Lines);
			TArray<FTextLayout::FNewLineData> Result;
			Result.Reserve(Lines.Num());
			const auto& Normal = static_cast<FSlateTextLayout&>(Layout).GetDefaultTextStyle();
			int32 Cursor = 0;
			for (const FTextRange& Range : Lines)
			{
				auto Text = MakeShared<FString>(Source.Mid(Range.BeginIndex, Range.Len()));
				TArray<TSharedRef<IRun>> Runs;
				int32 Start = 0;
				auto Append = [&](int32 End, const FSlateColor& Color)
				{
					FTextBlockStyle Style = Normal;
					Style.SetColorAndOpacity(Color);
					Runs.Add(FSlateTextRun::Create(FRunInfo(), Text, Style, FTextRange(Start, End)));
					Start = End;
				};
				while (Tokens.IsValidIndex(Cursor) && Tokens[Cursor].Span.End() <= Range.BeginIndex) { ++Cursor; }
				for (; Tokens.IsValidIndex(Cursor); ++Cursor)
				{
					const auto& Token = Tokens[Cursor];
					if (Token.Span.Offset >= Range.EndIndex) { break; }
					const auto Color = Classify(Token);
					if (Color == FStyleColors::Foreground) { continue; }
					const int32 Left = Token.Span.Offset - Range.BeginIndex;
					if (Left > Start) { Append(Left, FStyleColors::Foreground); }
					Append(FMath::Min(Token.Span.End(), Range.EndIndex) - Range.BeginIndex, Color);
				}
				if (Start < Range.Len() || !Runs.Num()) { Append(Range.Len(), FStyleColors::Foreground); }
				Result.Emplace(MoveTemp(Text), MoveTemp(Runs));
			}
			Layout.AddLines(Result);
		}

	private:
		static FSlateColor Classify(const Lang::FToken& Token)
		{
			using Lang::ETokenKind;
			switch (Token.Kind)
			{
			case ETokenKind::Comment: return FStyleColors::AccentGray;
			case ETokenKind::String: return FStyleColors::AccentGreen;
			case ETokenKind::Number: return FStyleColors::AccentOrange;
			case ETokenKind::Invalid: return FStyleColors::Error;
			case ETokenKind::Identifier:
			{
				static const TSet<FString> Declarations = {
					TEXT("Skill"), TEXT("SkillSet"), TEXT("Action"), TEXT("Library"), TEXT("StateTree"), TEXT("SkillRoutes"),
					TEXT("Timeline"), TEXT("Template"), TEXT("Transitions"), TEXT("Markers"), TEXT("Snapshot"), TEXT("Animation"), TEXT("Effects"), TEXT("Tracks"),
					TEXT("Require"), TEXT("Hit"), TEXT("Inputs"), TEXT("Skills"), TEXT("Params"), TEXT("Cost"), TEXT("Roles")
				};
				static const TSet<FString> Operators = {
					TEXT("use"), TEXT("as"), TEXT("from"), TEXT("on"), TEXT("include"), TEXT("within"), TEXT("priority"), TEXT("if")
				};
				if (Declarations.Contains(Token.Text)) { return FStyleColors::AccentBlue; }
				if (Operators.Contains(Token.Text)) { return FStyleColors::AccentPink; }
				break;
			}
			default: break;
			}
			return FStyleColors::Foreground;
		}
	};
}
