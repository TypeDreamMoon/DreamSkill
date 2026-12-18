// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillExpression.h"

#include "Internationalization/TextChar.h"

namespace UE::DreamSkill::Expression
{
	using EUnit = EDreamSkillUnit;
	using FValue = FDreamSkillValue;

	static bool Digit(TCHAR Ch) { return Ch >= TEXT('0') && Ch <= TEXT('9'); }

	static bool Numeric(EUnit Unit) { return Unit <= EUnit::Speed; }

	static FValue Boolean(bool bValue) { return { bValue ? 1.0 : 0.0, EUnit::Bool }; }

	static int32 Precedence(FStringView Op)
	{
		if (Op == TEXT("||")) { return 1; }
		if (Op == TEXT("&&")) { return 2; }
		if (Op == TEXT("==") || Op == TEXT("!=")) { return 3; }
		if (Op == TEXT("<") || Op == TEXT("<=") || Op == TEXT(">") || Op == TEXT(">=")) { return 4; }
		if (Op == TEXT("+") || Op == TEXT("-")) { return 5; }
		if (Op == TEXT("*") || Op == TEXT("/")) { return 6; }
		return 0;
	}

	struct FParser
	{
		const FString& Source;
		const FDreamSkillExpressionContext& Context;
		FString& Error;
		int32 Pos = 0;

		bool Fail(int32 At, const FString& Reason)
		{
			Error = FString::Printf(TEXT("Expression at character %d: %s"), At + 1, *Reason);
			return false;
		}

		bool Validate(int32 At, const FValue& Value)
		{
			if (!FMath::IsFinite(Value.Number)) { return Fail(At, TEXT("Non-finite value.")); }
			if (Numeric(Value.Unit)
				|| (Value.Unit == EUnit::Bool && (Value.Number == 0 || Value.Number == 1))
				|| (Value.Unit == EUnit::Name && !Value.Name.IsNone())) { return true; }
			return Fail(At, TEXT("Invalid expression value or type."));
		}

		TCHAR Peek(int32 Ahead = 0) const
		{
			return Ahead < Source.Len() - Pos ? Source[Pos + Ahead] : TEXT('\0');
		}

		void Space()
		{
			while (FChar::IsWhitespace(Peek())) { ++Pos; }
		}

		bool Take(TCHAR Ch)
		{
			Space();
			if (Peek() != Ch) { return false; }
			++Pos;
			return true;
		}

		int32 IdentifierWidth(int32 At, bool bFirst) const
		{
			if (At >= Source.Len()) { return 0; }
			int32 Width = 1;
			const UTF32CHAR Ch = FTextChar::GetCodepoint(*Source + At, &Width);
			return Ch == TEXT('_') || FTextChar::IsAlpha(Ch) || (Ch >= 0x3400 && Ch <= 0x4DBF) || (Ch >= 0x4E00 && Ch <= 0x9FFF)
				|| (!bFirst && FTextChar::IsDigit(Ch)) ? Width : 0;
		}

		bool ReadName(FString& Name)
		{
			do
			{
				Space();
				const int32 Start = Pos;
				while (const int32 Width = IdentifierWidth(Pos, Pos == Start)) { Pos += Width; }
				if (Pos == Start) { return Fail(Pos, TEXT("Expected an identifier.")); }
				if (!Name.IsEmpty()) { Name.AppendChar(TEXT('.')); }
				Name += Source.Mid(Start, Pos - Start);
				if (Name.Len() >= NAME_SIZE) { return Fail(Start, TEXT("Name is too long.")); }
			} while (Take(TEXT('.')));
			return true;
		}

		bool Literal(FValue& Out, bool bRun)
		{
			const int32 Start = Pos;
			while (Digit(Peek())) { ++Pos; }
			if (Peek() == TEXT('.'))
			{
				++Pos;
				if (!Digit(Peek())) { return Fail(Pos, TEXT("Expected decimal digits.")); }
				while (Digit(Peek())) { ++Pos; }
			}
			Out.Number = FCString::Atod(*Source.Mid(Start, Pos - Start));
			if (!Validate(Start, Out)) { return false; }

			const int32 BeginUnit = Pos;
			if (Peek() == TEXT('%')) { ++Pos; }
			else { while (const int32 Width = IdentifierWidth(Pos, false)) { Pos += Width; } }
			const FStringView Unit(*Source + BeginUnit, Pos - BeginUnit);
			if (Unit.IsEmpty()) { return true; }
			if (Unit.Equals(TEXT("cm")))
			{
				if (Peek() == TEXT('/') && Peek(1) == TEXT('s') && !IdentifierWidth(Pos + 2, false))
				{
					Pos += 2;
					Out.Unit = EUnit::Speed;
				}
				else { Out.Unit = EUnit::Distance; }
				return true;
			}
			Out.Unit = EUnit::Time;
			if (Unit.Equals(TEXT("ms"))) { Out.Number /= 1000.0; }
			else if (Unit.Equals(TEXT("f")))
			{
				if (!bRun) { return true; }
				if (Context.FrameRate <= 0 || !FMath::IsFinite(Context.FrameRate)) { return Fail(Start, TEXT("Missing positive frame rate.")); }
				Out.Number /= Context.FrameRate;
			}
			else if (Unit.Equals(TEXT("%")))
			{
				if (!bRun) { return true; }
				if (Context.DurationSeconds <= 0 || !FMath::IsFinite(Context.DurationSeconds)) { return Fail(Start, TEXT("Missing positive duration.")); }
				Out.Number = (Out.Number / 100.0) * Context.DurationSeconds;
			}
			else if (!Unit.Equals(TEXT("s"))) { return Fail(BeginUnit, TEXT("Unknown numeric unit.")); }
			return Validate(Start, Out);
		}

		bool Binary(int32 At, FStringView Op, FValue& A, const FValue& B)
		{
			const bool bSame = A.Unit == B.Unit;
			if (Op == TEXT("&&") || Op == TEXT("||"))
			{
				// Short-circuited operations never reach this point. The right operand decides the result.
				if (B.Unit != EUnit::Bool) { return Fail(At, TEXT("Logical operators require Bool.")); }
				A = B;
				return true;
			}
			if (Op == TEXT("==") || Op == TEXT("!="))
			{
				if (!bSame) { return Fail(At, TEXT("Equality requires matching types.")); }
				const bool bEqual = A.Unit == EUnit::Name ? A.Name == B.Name : A.Number == B.Number;
				A = Boolean(bEqual == (Op == TEXT("==")));
				return true;
			}
			if (!Numeric(A.Unit) || !Numeric(B.Unit)) { return Fail(At, TEXT("Expected numeric operands.")); }
			if (Op == TEXT("*"))
			{
				if (A.Unit == EUnit::Scalar) { A.Unit = B.Unit; }
				else if ((A.Unit == EUnit::Speed && B.Unit == EUnit::Time)
					|| (A.Unit == EUnit::Time && B.Unit == EUnit::Speed)) { A.Unit = EUnit::Distance; }
				else if (B.Unit != EUnit::Scalar) { return Fail(At, TEXT("Unsupported product of units.")); }
				A.Number *= B.Number;
			}
			else if (Op == TEXT("/"))
			{
				if (B.Number == 0) { return Fail(At, TEXT("Division by zero.")); }
				if (bSame) { A.Unit = EUnit::Scalar; }
				else if (A.Unit == EUnit::Distance && B.Unit == EUnit::Time) { A.Unit = EUnit::Speed; }
				else if (A.Unit == EUnit::Distance && B.Unit == EUnit::Speed) { A.Unit = EUnit::Time; }
				else if (B.Unit != EUnit::Scalar) { return Fail(At, TEXT("Unsupported quotient of units.")); }
				A.Number /= B.Number;
			}
			else if (!bSame) { return Fail(At, TEXT("Expected matching units.")); }
			else if (Op == TEXT("+")) { A.Number += B.Number; }
			else if (Op == TEXT("-")) { A.Number -= B.Number; }
			else if (Op == TEXT(">")) { A = Boolean(A.Number > B.Number); }
			else if (Op == TEXT(">=")) { A = Boolean(A.Number >= B.Number); }
			else if (Op == TEXT("<")) { A = Boolean(A.Number < B.Number); }
			else { A = Boolean(A.Number <= B.Number); }
			return Validate(At, A);
		}

		bool Function(int32 At, const FString& Name, bool bRun, FValue& Out)
		{
			const bool bTable = Name.Equals(TEXT("Table"), ESearchCase::CaseSensitive);
			const bool bCurve = Name.Equals(TEXT("Curve"), ESearchCase::CaseSensitive);
			const bool bClamp = Name.Equals(TEXT("Clamp"), ESearchCase::CaseSensitive);
			const bool bMin = Name.Equals(TEXT("Min"), ESearchCase::CaseSensitive);
			const bool bMax = Name.Equals(TEXT("Max"), ESearchCase::CaseSensitive);
			TArray<FValue> Args;
			if (!Take(TEXT(')')))
			{
				do
				{
					const int32 Index = Args.Num();
					FValue& Arg = Args.AddDefaulted_GetRef();
					// Asset and column identifiers are literal names, never variable lookups.
					if (((bTable || bCurve) && Index == 0) || (bTable && Index == 2))
					{
						FString Id;
						if (!ReadName(Id)) { return false; }
						Arg = { 0, EUnit::Name, FName(*Id) };
						if (!Validate(At, Arg)) { return false; }
					}
					else if (!Parse(1, bRun, Arg)) { return false; }
				} while (Take(TEXT(',')));
				if (!Take(TEXT(')'))) { return Fail(Pos, TEXT("Expected ',' or ')' after argument.")); }
			}
			if (((bTable || bClamp) && Args.Num() != 3) || ((bCurve || bMin || bMax) && Args.Num() != 2))
			{
				return Fail(At, TEXT("Wrong argument count for ") + Name);
			}
			if (!bRun) { return true; }
			if (bMin || bMax || bClamp)
			{
				Out = Args[0];
				if (!Numeric(Out.Unit) || Args[1].Unit != Out.Unit || (bClamp && Args[2].Unit != Out.Unit))
				{
					return Fail(At, TEXT("Expected numeric arguments with matching units."));
				}
				if (bClamp)
				{
					if (Args[1].Number > Args[2].Number) { return Fail(At, TEXT("Clamp minimum exceeds maximum.")); }
					Out.Number = FMath::Clamp(Out.Number, Args[1].Number, Args[2].Number);
				}
				else if (bMin) { Out.Number = FMath::Min(Out.Number, Args[1].Number); }
				else { Out.Number = FMath::Max(Out.Number, Args[1].Number); }
				return true;
			}
			if ((bTable || bCurve) && Args[1].Unit != EUnit::Scalar) { return Fail(At, TEXT("Expected a scalar lookup key.")); }
			FString Reason;
			bool bOk;
			if (bTable) { bOk = Context.Table && Context.Table(Args[0].Name, Args[1].Number, Args[2].Name, Out.Number, Reason); }
			else if (bCurve) { bOk = Context.Curve && Context.Curve(Args[0].Name, Args[1].Number, Out.Number, Reason); }
			else { bOk = Context.Call && Context.Call(FName(*Name), Args, Out, Reason); }
			if (!bOk) { return Fail(At, Reason.IsEmpty() ? TEXT("Unresolved function ") + Name : Reason); }
			return Validate(At, Out);
		}

		bool Primary(bool bRun, FValue& Out)
		{
			Space();
			const int32 At = Pos;
			const TCHAR Ch = Peek();
			if (Ch == TEXT('!') || Ch == TEXT('-'))
			{
				++Pos;
				if (!Parse(7, bRun, Out)) { return false; }
				if (!bRun) { return true; }
				if (Ch == TEXT('!') && Out.Unit == EUnit::Bool) { Out = Boolean(Out.Number == 0); }
				else if (Ch == TEXT('-') && Numeric(Out.Unit)) { Out.Number = -Out.Number; }
				else { return Fail(At, TEXT("Invalid unary operand.")); }
				return true;
			}
			if (Take(TEXT('(')))
			{
				if (!Parse(1, bRun, Out)) { return false; }
				return Take(TEXT(')')) || Fail(Pos, TEXT("Expected ')'."));
			}
			if (Digit(Ch)) { return Literal(Out, bRun); }

			FString Name;
			if (!ReadName(Name)) { return false; }
			if (Name.Equals(TEXT("true"), ESearchCase::CaseSensitive)) { Out = Boolean(true); return true; }
			if (Name.Equals(TEXT("false"), ESearchCase::CaseSensitive)) { Out = Boolean(false); return true; }
			if (Take(TEXT('('))) { return Function(At, Name, bRun, Out); }
			if (!bRun) { return true; }
			FString Reason;
			if (!Context.Resolve || !Context.Resolve(FName(*Name), Out, Reason))
			{
				return Fail(At, Reason.IsEmpty() ? TEXT("Unknown variable ") + Name : Reason);
			}
			return Validate(At, Out);
		}

		bool Parse(int32 MinPrecedence, bool bRun, FValue& Out)
		{
			// Count re-entry through Resolve and Call as well as nested parentheses and unary operators.
			static thread_local int32 Depth = 0;
			if (Depth >= 64) { return Fail(Pos, TEXT("Expression nesting limit exceeded.")); }
			TGuardValue<int32> Guard(Depth, Depth + 1);
			if (!Primary(bRun, Out)) { return false; }
			for (;;)
			{
				Space();
				const int32 At = Pos;
				FStringView Op(*Source + Pos, FMath::Min(2, Source.Len() - Pos));
				if (Op.Len() == 2 && !Precedence(Op)) { Op = Op.Left(1); }
				const int32 Priority = Precedence(Op);
				if (Priority < MinPrecedence) { return true; }
				Pos += Op.Len();
				bool bRight = bRun;
				if (bRun && (Op == TEXT("&&") || Op == TEXT("||")))
				{
					if (Out.Unit != EUnit::Bool) { return Fail(At, TEXT("Logical operators require Bool.")); }
					bRight = Op == TEXT("&&") ? Out.Number != 0 : Out.Number == 0;
				}
				FValue Right;
				if (!Parse(Priority + 1, bRight, Right)) { return false; }
				if (bRight && !Binary(At, Op, Out, Right)) { return false; }
			}
		}
	};
}

bool FDreamSkillExpression::Evaluate(const FString& Source, const FDreamSkillExpressionContext& Context,
	FDreamSkillValue& Out, FString& Error)
{
	UE::DreamSkill::Expression::FParser Parser{ Source, Context, Error };
	FDreamSkillValue Value;
	if (!Parser.Parse(1, true, Value)) { return false; }
	if (Parser.Pos != Source.Len()) { return Parser.Fail(Parser.Pos, TEXT("Unexpected token.")); }
	Error.Reset();
	Out = Value;
	return true;
}
