// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillParser.h"

namespace UE::DreamSkill::Lang::Private
{
	/** Cursor indexes the original token stream. Trivia is never removed from the document. */
	struct FReader
	{
		FDocument& Doc;
		TArray<FDiagnostic>& Errors;
		int32 Pos = 0;
		int32 Previous = 0;

		FReader(FDocument& InDoc, TArray<FDiagnostic>& InErrors) : Doc(InDoc), Errors(InErrors)
		{
			SkipTrivia();
		}

		void SkipTrivia()
		{
			while (Doc.Tokens[Pos].IsTrivia()) ++Pos;
		}

		const FToken& Peek() const { return Doc.Tokens[Pos]; }
		bool End() const { return Peek().Is(ETokenKind::EndOfFile); }
		bool At(const TCHAR* Symbol) const { return Peek().Is(ETokenKind::Symbol) && Peek().Text == Symbol; }
		bool Word(const TCHAR* Name) const { return Peek().IsIdentifier(Name); }

		const FToken& Take()
		{
			Previous = Pos;
			if (!End()) ++Pos;
			SkipTrivia();
			return Doc.Tokens[Previous];
		}

		bool Accept(const TCHAR* Symbol)
		{
			if (!At(Symbol)) return false;
			Take();
			return true;
		}

		bool AcceptWord(const TCHAR* Name)
		{
			if (!Word(Name)) return false;
			Take();
			return true;
		}

		void Lines()
		{
			while (Peek().Is(ETokenKind::Newline)) Take();
		}

		FSpan ThroughLast(FSpan Start) const
		{
			Start.Length = Doc.Tokens[Previous].Span.End() - Start.Offset;
			return Start;
		}

		bool Error(const TCHAR* Code, const FString& Message, FSpan Span)
		{
			Errors.Add(FDiagnostic{Code, Message, Span});
			return false;
		}
		bool Error(const TCHAR* Code, const FString& Message) { return Error(Code, Message, Peek().Span); }

		bool Expect(const TCHAR* Symbol)
		{
			return Accept(Symbol) || Error(TEXT("DSK2001"), FString::Printf(TEXT("Expected '%s'."), Symbol));
		}

		bool Identifier(FString& Name, FSpan* Span = nullptr)
		{
			if (!Peek().Is(ETokenKind::Identifier)) return Error(TEXT("DSK2002"), TEXT("Expected an identifier."));
			if (Span) *Span = Peek().Span;
			Name = Take().Text;
			return true;
		}

		bool Reference(FString& Name)
		{
			if (!Identifier(Name)) return false;
			while (Accept(TEXT(".")))
			{
				FString Part;
				if (!Identifier(Part)) return false;
				Name += TEXT(".") + Part;
			}
			return true;
		}

		bool Time(FSpan& Span)
		{
			const FSpan Start = Peek().Span;
			const bool bMarker = Accept(TEXT("@"));
			if (bMarker)
			{
				FString Marker;
				if (!Identifier(Marker)) return false;
				if (!Accept(TEXT("+")) && !Accept(TEXT("-")))
				{
					Span = ThroughLast(Start);
					return true;
				}
			}
			const FToken& Value = Peek();
			if (!Value.Is(ETokenKind::Number) || !(Value.Unit.Equals(TEXT("s"), ESearchCase::CaseSensitive)
				|| Value.Unit.Equals(TEXT("ms"), ESearchCase::CaseSensitive) || Value.Unit.Equals(TEXT("f"), ESearchCase::CaseSensitive)
				|| (!bMarker && Value.Unit == TEXT("%"))))
			{
				return Error(TEXT("DSK2010"), bMarker ? TEXT("Expected a marker offset in s, ms or f.")
					: TEXT("Expected a time in s, ms, f, %, or a marker such as @Impact."));
			}
			Take();
			Span = ThroughLast(Start);
			return true;
		}

		int32 Precedence() const
		{
			if (At(TEXT("||"))) return 1;
			if (At(TEXT("&&"))) return 2;
			if (At(TEXT("==")) || At(TEXT("!="))) return 3;
			if (At(TEXT("<")) || At(TEXT(">")) || At(TEXT("<=")) || At(TEXT(">="))) return 4;
			if (At(TEXT("+")) || At(TEXT("-"))) return 5;
			if (At(TEXT("*")) || At(TEXT("/"))) return 6;
			return 0;
		}

		bool Elements(const TCHAR* Closing, bool bCall, int32 Depth)
		{
			if (Accept(Closing))
			{
				return bCall || FStringView(Closing) == TEXT("]") || Error(TEXT("DSK2003"), TEXT("Expected a grouped expression."));
			}
			TSet<FString> Named;
			do
			{
				if (bCall && Peek().Is(ETokenKind::Identifier))
				{
					const int32 SavedPos = Pos;
					const int32 SavedPrevious = Previous;
					const FToken& Key = Take();
					if (Accept(TEXT("=")))
					{
						if (Named.Contains(Key.Text)) return Error(TEXT("DSK2004"), TEXT("Duplicate named argument."), Key.Span);
						Named.Add(Key.Text);
					}
					else
					{
						Pos = SavedPos;
						Previous = SavedPrevious;
					}
				}
				if (!Expression(1, Depth + 1)) return false;
			} while (Accept(TEXT(",")));
			return Expect(Closing);
		}

		/** Consume an expression without evaluating it. The enclosing statement retains its exact source. */
		bool Expression(int32 Min = 1, int32 Depth = 0)
		{
			if (Depth > 96) return Error(TEXT("DSK2005"), TEXT("Expression nesting exceeds 96 levels."));
			if (Accept(TEXT("-")) || Accept(TEXT("!")))
			{
				if (!Expression(7, Depth + 1)) return false;
			}
			else if (Accept(TEXT("(")))
			{
				if (!Elements(TEXT(")"), false, Depth)) return false;
			}
			else if (Accept(TEXT("[")))
			{
				if (!Elements(TEXT("]"), false, Depth)) return false;
			}
			else if (At(TEXT("@")))
			{
				FSpan Ignored;
				if (!Time(Ignored)) return false;
			}
			else if (Peek().Is(ETokenKind::Identifier) || Peek().Is(ETokenKind::Number) || Peek().Is(ETokenKind::String))
			{
				Take();
			}
			else return Error(TEXT("DSK2003"), TEXT("Expected an expression."));

			for (;;)
			{
				if (Accept(TEXT(".")))
				{
					FString Member;
					if (!Identifier(Member)) return false;
				}
				else if (Accept(TEXT("(")))
				{
					if (!Elements(TEXT(")"), true, Depth)) return false;
				}
				else
				{
					const int32 Rank = Precedence();
					if (Rank < Min) break;
					Take();
					if (!Expression(Rank + 1, Depth + 1)) return false;
				}
			}
			return true;
		}
	};
}
