// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSource.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Lex
{
	using namespace Lang;

	// Source slices must remain contiguous even after a lexical error.
	static bool Covers(const FString& Source, TConstArrayView<FToken> Tokens)
	{
		int32 Offset = 0;
		for (int32 I = 0; I < Tokens.Num(); ++I)
		{
			const FToken& Token = Tokens[I];
			if (Token.Span.Offset != Offset || Token.Span.End() > Source.Len()) { return false; }
			if (Token.Is(ETokenKind::EndOfFile))
			{
				return I == Tokens.Num() - 1 && Offset == Source.Len() && Token.Span.Length == 0;
			}
			if (Token.Span.Length <= 0 || (!Token.Is(ETokenKind::String)
				&& !Token.Text.Equals(Source.Mid(Offset, Token.Span.Length), ESearchCase::CaseSensitive))) { return false; }
			Offset = Token.Span.End();
		}
		return false;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillLexSourceTest, "DreamSkill.Lang.Lex.Source",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillLexSourceTest::RunTest(const FString& Parameters)
	{
		const FString Source = TEXT("\uFEFFSkill 霜刃_剑2\r\n\tName = \"甲//乙\\\"\\\\\\t\\r\\n\" // 注释\r\n\n//末尾\r");
		TArray<FToken> Tokens;
		TArray<FDiagnostic> Errors;
		if (!TestTrue(TEXT("Tokenize mixed line endings"), Tokenize(Source, Tokens, Errors))
			|| !TestTrue(TEXT("Contiguous raw spans"), Covers(Source, Tokens))
			|| !TestEqual(TEXT("All trivia included"), Tokens.Num(), 18)) { return false; }

		TestTrue(TEXT("BOM has an offset but no display column"), Tokens[0].Is(ETokenKind::Bom) && Tokens[0].IsTrivia()
			&& Tokens[1].Span.Offset == 1 && Tokens[1].Span.Column == 1 && Tokens[1].IsIdentifier(TEXT("Skill")));
		TestFalse(TEXT("Keywords are case sensitive"), Tokens[1].IsIdentifier(TEXT("skill")));
		TestTrue(TEXT("Chinese name"), Tokens[3].IsIdentifier(TEXT("霜刃_剑2")) && Tokens[3].Span.Column == 7);
		TestTrue(TEXT("CRLF stays one significant token"), Tokens[4].Is(ETokenKind::Newline)
			&& Tokens[4].Span.Length == 2 && !Tokens[4].IsTrivia());
		TestTrue(TEXT("Tab occupies one source column"), Tokens[5].Is(ETokenKind::Whitespace)
			&& Tokens[6].Span.Line == 2 && Tokens[6].Span.Column == 2);
		TestTrue(TEXT("Decoded string and literal slashes"), Tokens[10].Is(ETokenKind::String)
			&& Tokens[10].Text == TEXT("甲//乙\"\\\t\r\n"));
		TestTrue(TEXT("Comment ends before CRLF"), Tokens[12].Is(ETokenKind::Comment) && Tokens[12].Text == TEXT("// 注释"));
		TestTrue(TEXT("Mixed line endings counted once"), Tokens.Last().Span.Line == 5 && Tokens.Last().Span.Column == 1);
		TestTrue(TEXT("Empty source replaces previous tokens"), Tokenize(TEXT(""), Tokens, Errors)
			&& Tokens.Num() == 1 && Covers(TEXT(""), Tokens));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillLexUnitsTest, "DreamSkill.Lang.Lex.Units",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillLexUnitsTest::RunTest(const FString& Parameters)
	{
		const FString Source = TEXT("@Impact-2f..@结束+60ms 0.65s..95% 4800cm/s 320cm/speed -650 1..2 ")
			TEXT("A.* -> B <= C >= D == E != F && !G || H < I > J : [K,L] {M(N)}");
		TArray<FToken> Tokens;
		TArray<FDiagnostic> Errors;
		if (!TestTrue(TEXT("Time ranges, speed, division and guards"), Tokenize(Source, Tokens, Errors))
			|| !TestTrue(TEXT("No skipped characters"), Covers(Source, Tokens))) { return false; }

		TArray<FString> Symbols;
		TArray<FString> Units;
		TArray<double> Numbers;
		for (const auto& Token : Tokens)
		{
			if (Token.Is(ETokenKind::Symbol)) { Symbols.Add(Token.Text); }
			if (Token.Is(ETokenKind::Number))
			{
				Units.Add(Token.Unit);
				Numbers.Add(Token.Number);
			}
		}
		TestEqual(TEXT("Longest matching operators"), FString::Join(Symbols, TEXT(" ")),
			FString(TEXT("@ - .. @ + .. / - .. . * -> <= >= == != && ! || < > : [ , ] { ( ) }")));
		TestEqual(TEXT("Units belong to their number"), FString::Join(Units, TEXT("|")), FString(TEXT("f|ms|s|%|cm/s|cm|||")));
		const TArray<double> Expected = { 2, 60, 0.65, 95, 4800, 320, 650, 1, 2 };
		TestTrue(TEXT("No conversion, rounding or absorbed unary minus"), Numbers == Expected);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillLexDiagnosticsTest, "DreamSkill.Lang.Lex.Diagnostics",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillLexDiagnosticsTest::RunTest(const FString& Parameters)
	{
		const FString Broken = TEXT("甲 #\r\n\"a\\q\"\n\"缺尾\r12.3.4ms 1MS\nSkill");
		TArray<FToken> Tokens;
		TArray<FDiagnostic> Errors;
		if (!TestFalse(TEXT("Reject malformed input"), Tokenize(Broken, Tokens, Errors))
			|| !TestTrue(TEXT("Continue to the last line"), Covers(Broken, Tokens)
				&& Tokens.Num() >= 2 && Tokens[Tokens.Num() - 2].IsIdentifier(TEXT("Skill")))
			|| !TestEqual(TEXT("One diagnostic per bad spelling"), Errors.Num(), 5)) { return false; }
		auto Check = [&](int32 Index, const TCHAR* Code, int32 Line, int32 Column, const TCHAR* Spelling)
		{
			const FDiagnostic& Error = Errors[Index];
			const FSpan& Span = Error.Span;
			TestTrue(Code, Error.Code == Code && !Error.Message.IsEmpty() && Span.Line == Line
				&& Span.Column == Column && Broken.Mid(Span.Offset, Span.Length) == Spelling);
		};
		Check(0, TEXT("DSK1001"), 1, 3, TEXT("#"));
		Check(1, TEXT("DSK1002"), 2, 3, TEXT("\\q"));
		Check(2, TEXT("DSK1003"), 3, 1, TEXT("\"缺尾"));
		Check(3, TEXT("DSK1004"), 4, 5, TEXT("."));
		Check(4, TEXT("DSK1005"), 4, 11, TEXT("MS"));
		TestTrue(TEXT("A clean retry resets diagnostics"), Tokenize(TEXT("0s"), Tokens, Errors) && Errors.IsEmpty());
		return !HasAnyErrors();
	}
}
#endif
