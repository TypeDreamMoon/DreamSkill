// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSource.h"
#include "Internationalization/TextChar.h"

namespace UE::DreamSkill::Lang::SourcePrivate
{
	static bool Digit(TCHAR Ch)
	{
		return Ch >= TEXT('0') && Ch <= TEXT('9');
	}

	static bool LineBreak(TCHAR Ch)
	{
		return Ch == TEXT('\r') || Ch == TEXT('\n');
	}

	static bool Letter(UTF32CHAR Ch)
	{
		// Keep Chinese identifiers usable even in Core builds without ICU.
		return Ch == TEXT('_') || (Ch >= 0x3400 && Ch <= 0x4DBF) || (Ch >= 0x4E00 && Ch <= 0x9FFF)
			|| FTextChar::IsAlpha(Ch);
	}

	static bool IsUnit(const FString& Unit)
	{
		if (Unit.IsEmpty()) { return true; }
		for (const TCHAR* Name : { TEXT("s"), TEXT("ms"), TEXT("f"), TEXT("%"), TEXT("cm"), TEXT("cm/s") })
		{
			if (Unit.Equals(Name, ESearchCase::CaseSensitive)) { return true; }
		}
		return false;
	}

	static bool Pair(TCHAR First, TCHAR Second)
	{
		return (First == TEXT('.') && Second == TEXT('.')) || (First == TEXT('-') && Second == TEXT('>'))
			|| (First == TEXT('&') && Second == TEXT('&')) || (First == TEXT('|') && Second == TEXT('|'))
			|| (Second == TEXT('=') && (First == TEXT('=') || First == TEXT('!') || First == TEXT('<') || First == TEXT('>')));
	}

	struct FLexer
	{
		const FString& Source;
		TArray<FToken>& Tokens;
		TArray<FDiagnostic>& Diagnostics;
		int32 Pos = 0;
		int32 Line = 1;
		int32 LineStart = 0;

		TCHAR Peek(int32 Ahead = 0) const
		{
			return Ahead < Source.Len() - Pos ? Source[Pos + Ahead] : TEXT('\0');
		}

		FSpan Span(int32 Start, int32 Length) const
		{
			return { Start, Length, Line, Start - LineStart + 1 };
		}

		FToken& Emit(ETokenKind Kind, int32 Start)
		{
			FToken& Token = Tokens.AddDefaulted_GetRef();
			Token.Kind = Kind;
			Token.Span = Span(Start, Pos - Start);
			Token.Text = Source.Mid(Start, Pos - Start);
			return Token;
		}

		void Error(const TCHAR* Code, FString Message, FSpan Where)
		{
			Diagnostics.Add(FDiagnostic{ Code, MoveTemp(Message), Where });
		}

		int32 IdentifierWidth(int32 Offset) const
		{
			if (Offset >= Source.Len()) { return 0; }
			int32 Width = 1;
			const UTF32CHAR Ch = FTextChar::GetCodepoint(*Source + Offset, &Width);
			return Letter(Ch) || FTextChar::IsDigit(Ch) ? Width : 0;
		}

		void ReadString()
		{
			const int32 Start = Pos++;
			FString Value;
			while (Pos < Source.Len() && !LineBreak(Peek()))
			{
				const TCHAR Ch = Source[Pos++];
				if (Ch == TEXT('"'))
				{
					Emit(ETokenKind::String, Start).Text = MoveTemp(Value);
					return;
				}
				if (Ch != TEXT('\\'))
				{
					Value.AppendChar(Ch);
					continue;
				}
				if (Pos == Source.Len() || LineBreak(Peek())) { break; }
				const TCHAR Escape = Source[Pos++];
				switch (Escape)
				{
				case TEXT('"'):  Value.AppendChar(TEXT('"')); break;
				case TEXT('\\'): Value.AppendChar(TEXT('\\')); break;
				case TEXT('n'):  Value.AppendChar(TEXT('\n')); break;
				case TEXT('r'):  Value.AppendChar(TEXT('\r')); break;
				case TEXT('t'):  Value.AppendChar(TEXT('\t')); break;
				default:
					Error(TEXT("DSK1002"), TEXT("Unknown string escape."), Span(Pos - 2, 2));
					Value.AppendChar(TEXT('\\'));
					Value.AppendChar(Escape);
					break;
				}
			}
			// Leave the newline for the statement reader even in a broken document.
			const FToken& Bad = Emit(ETokenKind::Invalid, Start);
			Error(TEXT("DSK1003"), TEXT("Expected a closing double quote before the end of this line."), Bad.Span);
		}

		void ReadNumber()
		{
			const int32 Start = Pos;
			while (Digit(Peek())) { ++Pos; }
			if (Peek() == TEXT('.') && Peek(1) != TEXT('.'))
			{
				++Pos;
				if (!Digit(Peek()))
				{
					Emit(ETokenKind::Invalid, Start);
					Error(TEXT("DSK1004"), TEXT("Expected digits after the decimal point."), Span(Pos - 1, 1));
					return;
				}
				while (Digit(Peek())) { ++Pos; }
				if (Peek() == TEXT('.') && Digit(Peek(1)))
				{
					const int32 Extra = Pos++;
					while (Digit(Peek())) { ++Pos; }
					Emit(ETokenKind::Invalid, Start);
					Error(TEXT("DSK1004"), TEXT("A number may have only one decimal point."), Span(Extra, 1));
					return;
				}
			}

			const int32 UnitStart = Pos;
			if (Peek() == TEXT('%'))
			{
				++Pos;
			}
			else
			{
				while (const int32 Width = IdentifierWidth(Pos)) { Pos += Width; }
				// In 4800cm/s the slash belongs to the unit. In 4800cm/speed it is division.
				if (Pos - UnitStart == 2 && Source[UnitStart] == TEXT('c') && Source[UnitStart + 1] == TEXT('m')
					&& Peek() == TEXT('/') && Peek(1) == TEXT('s') && !IdentifierWidth(Pos + 2))
				{
					Pos += 2;
				}
			}
			FToken& Token = Emit(ETokenKind::Number, Start);
			Token.Unit = Source.Mid(UnitStart, Pos - UnitStart);
			if (!IsUnit(Token.Unit))
			{
				Token.Kind = ETokenKind::Invalid;
				Error(TEXT("DSK1005"), FString::Printf(TEXT("Unknown unit '%s'."), *Token.Unit), Span(UnitStart, Pos - UnitStart));
				return;
			}
			Token.Number = FCString::Atod(*Token.Text);
			if (!FMath::IsFinite(Token.Number))
			{
				Token.Kind = ETokenKind::Invalid;
				Error(TEXT("DSK1006"), TEXT("Number out of range."), Span(Start, UnitStart - Start));
			}
		}

		void Run()
		{
			if (Peek() == static_cast<TCHAR>(0xFEFF))
			{
				++Pos;
				Emit(ETokenKind::Bom, 0);
				LineStart = Pos;
			}
			while (Pos < Source.Len())
			{
				const int32 Start = Pos;
				const TCHAR Ch = Peek();
				if (LineBreak(Ch))
				{
					Pos += Ch == TEXT('\r') && Peek(1) == TEXT('\n') ? 2 : 1;
					Emit(ETokenKind::Newline, Start);
					++Line;
					LineStart = Pos;
				}
				else if (Ch == TEXT(' ') || Ch == TEXT('\t'))
				{
					do { ++Pos; } while (Peek() == TEXT(' ') || Peek() == TEXT('\t'));
					Emit(ETokenKind::Whitespace, Start);
				}
				else if (Ch == TEXT('/') && Peek(1) == TEXT('/'))
				{
					Pos += 2;
					while (Pos < Source.Len() && !LineBreak(Peek())) { ++Pos; }
					Emit(ETokenKind::Comment, Start);
				}
				else if (Ch == TEXT('"'))
				{
					ReadString();
				}
				else if (Digit(Ch))
				{
					ReadNumber();
				}
				else if (Pair(Ch, Peek(1)))
				{
					Pos += 2;
					Emit(ETokenKind::Symbol, Start);
				}
				else if (Ch != 0 && FCString::Strchr(TEXT("{}[](),.:@=+-*/!<>"), Ch))
				{
					++Pos;
					Emit(ETokenKind::Symbol, Start);
				}
				else
				{
					int32 Width = 1;
					const UTF32CHAR Codepoint = FTextChar::GetCodepoint(*Source + Pos, &Width);
					Pos += Width;
					if (Letter(Codepoint))
					{
						while (const int32 NextWidth = IdentifierWidth(Pos)) { Pos += NextWidth; }
						Emit(ETokenKind::Identifier, Start);
					}
					else
					{
						const FToken& Bad = Emit(ETokenKind::Invalid, Start);
						Error(TEXT("DSK1001"), FString::Printf(TEXT("Unexpected character U+%04X."), static_cast<uint32>(Codepoint)), Bad.Span);
					}
				}
			}
			Emit(ETokenKind::EndOfFile, Pos);
		}
	};
}

namespace UE::DreamSkill::Lang
{
	bool Tokenize(const FString& Source, TArray<FToken>& OutTokens, TArray<FDiagnostic>& OutDiagnostics)
	{
		OutTokens.Reset();
		OutDiagnostics.Reset();
		SourcePrivate::FLexer{ Source, OutTokens, OutDiagnostics }.Run();
		return OutDiagnostics.IsEmpty();
	}
}
