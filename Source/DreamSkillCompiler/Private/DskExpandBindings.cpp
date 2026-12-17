// Copyright DreamMoon. All Rights Reserved.

#include "DskExpandContext.h"
#include "Algo/BinarySearch.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Compiler::Expansion
{
	namespace
	{
		using FTokens = TArray<const FToken*>;

		FTokens TokensIn(const FDocument& Doc, FSpan Span)
		{
			FTokens Result;
			const int32 First = Algo::LowerBoundBy(Doc.Tokens, Span.Offset, [](const FToken& T) { return T.Span.Offset; });
			for (int32 I = First; I < Doc.Tokens.Num() && Doc.Tokens[I].Span.Offset < Span.End(); ++I)
			{
				if (!Doc.Tokens[I].IsTrivia()) Result.Add(&Doc.Tokens[I]);
			}
			return Result;
		}

		bool IsSymbol(const FTokens& Tokens, int32 Index, const TCHAR* Symbol)
		{
			return Tokens.IsValidIndex(Index) && Tokens[Index]->Is(ETokenKind::Symbol) && Tokens[Index]->Text == Symbol;
		}

		// Classify literal arguments without guessing the types of arbitrary runtime expressions.
		FString LiteralType(const FTokens& Tokens)
		{
			const int32 Start = IsSymbol(Tokens, 0, TEXT("-")) ? 1 : 0;
			if (!Tokens.IsValidIndex(Start)) return {};
			const FToken& First = *Tokens[Start];
			if (Tokens.Num() == Start + 1 && First.Is(ETokenKind::Number))
			{
				if (First.Unit.IsEmpty()) return First.Text.IsNumeric() && !First.Text.Contains(TEXT(".")) ? TEXT("Int") : TEXT("Float");
				if (First.Unit == TEXT("cm")) return TEXT("Distance");
				if (First.Unit == TEXT("cm/s")) return TEXT("Speed");
				return TEXT("Time");
			}
			if (IsSymbol(Tokens, 0, TEXT("@"))) return TEXT("Time");
			if (Tokens.Num() == 1 && First.Is(ETokenKind::String)) return TEXT("String");
			if (First.IsIdentifier(TEXT("true")) || First.IsIdentifier(TEXT("false"))) return TEXT("Bool");
			for (int32 I = 0; I < Tokens.Num(); ++I)
			{
				if (I % 2 == 0 ? !Tokens[I]->Is(ETokenKind::Identifier) : !IsSymbol(Tokens, I, TEXT("."))) return TEXT("Expression");
			}
			return TEXT("Symbol");
		}

		bool Accepts(const FString& Type, const FValue& Value)
		{
			const FString& Actual = Value.Type;
			if (Type == TEXT("Float") || Type == TEXT("Int"))
			{
				if (!Value.bCompound) return Actual == Type || (Type == TEXT("Float") && Actual == TEXT("Int"));
				// The parser has already checked operator placement. Type-check the substituted
				// arithmetic, keeping it symbolic so the caller's precedence can be preserved.
				TArray<FToken> Tokens;
				TArray<FDiagnostic> Errors;
				if (!Tokenize(Value.Text, Tokens, Errors)) return false;
				bool bNumber = false;
				for (const FToken& T : Tokens)
				{
					if (T.IsTrivia() || T.Is(ETokenKind::EndOfFile)) continue;
					if (T.Is(ETokenKind::Number))
					{
						if (!T.Unit.IsEmpty() || (Type == TEXT("Int") && T.Text.Contains(TEXT(".")))) return false;
						bNumber = true;
					}
					else if (!T.Is(ETokenKind::Symbol) || T.Text.Len() != 1 || !FCString::Strchr(TEXT("()+-*/"), T.Text[0])) return false;
				}
				return bNumber;
			}
			if (Type == TEXT("FX") || Type == TEXT("Name")) return Actual == TEXT("Symbol") || Actual == Type;
			return Type == Actual && Actual != TEXT("Expression") && Actual != TEXT("Symbol");
		}
	}

	bool FContext::Constant(FRef Decl, FValue& Out)
	{
		if (const FValue* Cached = Constants.Find(Decl.Node))
		{
			Out = *Cached;
			return true;
		}
		if (Active.Contains(Decl.Node) || Active.Num() >= 96)
		{
			return Fail(Decl, TEXT("DSK1209"), TEXT("Recursive or excessively deep constant definition."));
		}
		Active.Add(Decl.Node);
		ON_SCOPE_EXIT { Active.Remove(Decl.Node); };
		FRef Unused;
		if (!Rewrite(Decl, Decl.Node->ValueSpan, {}, Out, Unused)) return false;
		if (!Accepts(Decl.Node->Type, Out))
		{
			return Fail(Decl, TEXT("DSK1210"), FString::Printf(TEXT("Constant '%s' requires a %s value."),
				*Decl.Node->Name, *Decl.Node->Type), Decl.Node->ValueSpan);
		}
		Out.Type = Decl.Node->Type;
		Constants.Add(Decl.Node, Out);
		return true;
	}

	bool FContext::Rewrite(FRef Source, FSpan Range, const FBindings& Bindings, FValue& Out, FRef& Definition)
	{
		const FDocument& Doc = *Source.Doc;
		const FTokens Tokens = TokensIn(Doc, Range);
		Out = {};
		Out.Type = LiteralType(Tokens);
		Out.bCompound = Out.Type == TEXT("Expression");
		int32 Cursor = Range.Offset;
		for (int32 I = 0; I < Tokens.Num(); ++I)
		{
			const FToken& Token = *Tokens[I];
			// A member name, marker, named argument or callee is not a free parameter.
			if (!Token.Is(ETokenKind::Identifier) || IsSymbol(Tokens, I - 1, TEXT(".")) || IsSymbol(Tokens, I - 1, TEXT("@"))
				|| IsSymbol(Tokens, I + 1, TEXT("=")) || IsSymbol(Tokens, I + 1, TEXT("("))) continue;

			FValue Value;
			const int32 Start = I;
			if (const FValue* Bound = Bindings.Find(Token.Text))
			{
				Value = *Bound;
			}
			else
			{
				const bool bQualified = IsSymbol(Tokens, I + 1, TEXT(".")) && Tokens.IsValidIndex(I + 2);
				const bool bImported = bQualified && Imports.FindChecked(&Doc).Contains(Token.Text);
				if (!bImported && (bQualified || Doc.Nodes[Doc.Root].Kind != ENodeKind::Library)) continue;
				const FString Name = bImported ? Token.Text + TEXT(".") + Tokens[I + 2]->Text : Token.Text;
				const FRef Decl = Find(Doc, Name);
				if (!Decl && !bImported) continue;
				if (!Decl || Decl.Node->Kind != ENodeKind::Constant)
				{
					return Fail(Source, TEXT("DSK1211"), FString::Printf(TEXT("Unknown constant '%s'."), *Name), Token.Span);
				}
				if (!Constant(Decl, Value)) return false;
				if (!Definition) Definition = Decl;
				if (bImported) I += 2;
			}
			if (Start == 0 && I + 1 == Tokens.Num())
			{
				Out = MoveTemp(Value);
				return true;
			}
			Out.Text += Doc.Source.Mid(Cursor, Token.Span.Offset - Cursor);
			if (Out.Text.Len() + Value.Text.Len() > 1024 * 1024)
			{
				return Fail(Source, TEXT("DSK1215"), TEXT("Expanded expression exceeds the size limit."), Range);
			}
			Out.Text += Value.bCompound ? TEXT("(") + Value.Text + TEXT(")") : Value.Text;
			Cursor = Tokens[I]->Span.End();
		}
		Out.Text += Doc.Source.Mid(Cursor, Range.End() - Cursor);
		return true;
	}

	bool FContext::Bind(FRef Call, const FString& Expected, const FBindings& Outer, FRef& Template, FBindings& Out)
	{
		const FTokens Actual = TokensIn(*Call.Doc, Call.Node->ValueSpan);
		FString Callee;
		int32 Start = 0;
		while (Start < Actual.Num() && !IsSymbol(Actual, Start, TEXT("("))) Callee += Actual[Start++]->Text;
		Template = Find(*Call.Doc, Callee);
		if (!Template || Template.Node->Kind != ENodeKind::Template || !Template.Node->Type.Equals(Expected, ESearchCase::CaseSensitive))
		{
			return Fail(Call, TEXT("DSK1212"), FString::Printf(TEXT("Expected a %s template, got '%s'."), *Expected, *Callee), Call.Node->ValueSpan);
		}
		const FTokens Formal = TokensIn(*Template.Doc, Template.Node->ValueSpan);
		int32 Position = 0;
		int32 Depth = 0;
		++Start;
		for (int32 I = Start; I < Actual.Num(); ++I)
		{
			if (IsSymbol(Actual, I, TEXT("(")) || IsSymbol(Actual, I, TEXT("["))) ++Depth;
			if (Depth > 0)
			{
				if (IsSymbol(Actual, I, TEXT(")")) || IsSymbol(Actual, I, TEXT("]"))) --Depth;
				continue;
			}
			if (!IsSymbol(Actual, I, TEXT(",")) && !IsSymbol(Actual, I, TEXT(")"))) continue;
			if (Start == I) break;
			int32 Slot = INDEX_NONE;
			if (IsSymbol(Actual, Start + 1, TEXT("=")))
			{
				for (int32 J = 1; J < Formal.Num(); J += 3)
				{
					if (Formal[J]->Text.Equals(Actual[Start]->Text, ESearchCase::CaseSensitive)) Slot = J;
				}
				Start += 2;
			}
			else Slot = 3 * Position++ + 1;
			if (!Formal.IsValidIndex(Slot) || Start >= I || Out.Contains(Formal[Slot]->Text))
			{
				return Fail(Call, TEXT("DSK1213"), TEXT("Unknown, duplicate or excess template argument."), Actual[I - 1]->Span);
			}
			FSpan Range = Actual[Start]->Span;
			Range.Length = Actual[I - 1]->Span.End() - Range.Offset;
			FValue Value;
			FRef Unused;
			if (!Rewrite(Call, Range, Outer, Value, Unused)) return false;
			const FString& Required = Formal[Slot - 1]->Text;
			if (!Accepts(Required, Value))
			{
				return Fail(Call, TEXT("DSK1214"), FString::Printf(TEXT("Template argument '%s' requires %s, got %s."),
					*Formal[Slot]->Text, *Required, *Value.Type), Range);
			}
			Value.Type = Required;
			Out.Add(Formal[Slot]->Text, MoveTemp(Value));
			Start = I + 1;
		}
		if (Out.Num() != (Formal.Num() + 1) / 3)
		{
			return Fail(Call, TEXT("DSK1213"), FString::Printf(TEXT("Missing argument for template '%s'."), *Callee), Call.Node->ValueSpan);
		}
		return true;
	}
}
