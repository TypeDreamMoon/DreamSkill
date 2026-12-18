// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskTimelineClock.h"

namespace UE::DreamSkill::Compiler::Timeline::Numbers
{
	inline bool Scalar(const FWords& Words, int32& I, const TCHAR* Unit, double& Out)
	{
		const bool bNegative = Words.Symbol(I, TEXT("-"));
		if (bNegative) { ++I; }
		if (I >= Words.Num() || !Words[I].Is(ETokenKind::Number) || !Words[I].Unit.Equals(Unit, ESearchCase::CaseSensitive)
			|| !FMath::IsFinite(Words[I].Number) || Words[I].Number > MAX_flt) { return false; }
		Out = (bNegative ? -1. : 1.) * Words[I++].Number;
		return true;
	}

	inline bool Number(const FWords& Words, const TCHAR* Unit, float& Out)
	{
		int32 I = 0;
		double Value;
		if (!Scalar(Words, I, Unit, Value) || I != Words.Num()) { return false; }
		Out = float(Value);
		return true;
	}

	inline bool Triple(const FWords& Words, const TCHAR* Unit, double& X, double& Y, double& Z)
	{
		int32 I = 0;
		return Words.Symbol(I++, TEXT("(")) && Scalar(Words, I, Unit, X)
			&& Words.Symbol(I++, TEXT(",")) && Scalar(Words, I, Unit, Y)
			&& Words.Symbol(I++, TEXT(",")) && Scalar(Words, I, Unit, Z)
			&& Words.Symbol(I++, TEXT(")")) && I == Words.Num();
	}
}
