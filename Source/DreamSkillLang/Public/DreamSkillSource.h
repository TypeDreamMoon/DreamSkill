// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Lang
{
	/** Half-open TCHAR range in the original source. Lines and columns start at one.
	 * A leading BOM occupies an offset but no display column. A tab counts as one TCHAR. */
	struct DREAMSKILLLANG_API FSpan
	{
		int32 Offset = 0;
		int32 Length = 0;
		int32 Line = 1;
		int32 Column = 1;

		int32 End() const { return Offset + Length; }
	};

	struct DREAMSKILLLANG_API FDiagnostic
	{
		FString Code;
		FString Message;
		FSpan Span;
	};

	enum class ETokenKind : uint8
	{
		EndOfFile, Identifier, Number, String, Symbol,
		Comment, Newline, Whitespace, Bom, Invalid,
	};

	struct DREAMSKILLLANG_API FToken
	{
		ETokenKind Kind = ETokenKind::EndOfFile;
		FSpan Span;
		/** Original spelling except for String, which holds the unquoted, unescaped value. */
		FString Text;
		/** Number includes the unit in Text. The numeric value stays in the original unit. */
		FString Unit;
		double Number = 0.0;

		bool Is(ETokenKind InKind) const { return Kind == InKind; }
		bool IsIdentifier(const TCHAR* Name) const
		{
			return Is(ETokenKind::Identifier) && Text.Equals(Name, ESearchCase::CaseSensitive);
		}
		bool IsTrivia() const
		{
			return Is(ETokenKind::Whitespace) || Is(ETokenKind::Comment) || Is(ETokenKind::Bom);
		}
	};

	/** Replace both outputs. Tokens cover every source character and end with a single EOF,
	 * including on error. CRLF, LF and CR each form one Newline token. */
	DREAMSKILLLANG_API bool Tokenize(const FString& Source, TArray<FToken>& OutTokens, TArray<FDiagnostic>& OutDiagnostics);
}
