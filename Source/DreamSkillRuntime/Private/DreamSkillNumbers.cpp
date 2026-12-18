// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillNumbers.h"

#include "Curves/CurveFloat.h"
#include "Engine/DataTable.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"

bool UDreamSkillNumbers::ReadCell(FName Asset, double Row, FName Column, double& Out, FString& Error) const
{
	const UDataTable* Table = Tables.FindRef(Asset);
	if (!IsInGameThread() || !IsValid(Table) || !Table->GetRowStruct() || !FMath::IsFinite(Row)
		|| Row < 1 || Row > MAX_int32 || FMath::FloorToDouble(Row) != Row)
	{
		Error = TEXT("Expected a bound table and positive integer level: ") + Asset.ToString();
		return false;
	}
	const FName Id(*FString::FromInt(int32(Row)));
	const uint8* Data = Table->FindRowUnchecked(Id);
	const auto* Field = FindFProperty<FNumericProperty>(Table->GetRowStruct(), Column);
	if (!Data || !Field || Field->ArrayDim != 1 || Field->IsEnum())
	{
		Error = FString::Printf(TEXT("Missing row or nonnumeric cell %s[%s].%s"), *Asset.ToString(), *Id.ToString(), *Column.ToString());
		return false;
	}
	const void* Value = Field->ContainerPtrToValuePtr<void>(Data);
	const double Result = Field->IsFloatingPoint() ? Field->GetFloatingPointPropertyValue(Value)
		: (Field->IsA<FUInt64Property>() || Field->IsA<FUInt32Property>() || Field->IsA<FUInt16Property>() || Field->IsA<FByteProperty>()) ? double(Field->GetUnsignedIntPropertyValue(Value)) : double(Field->GetSignedIntPropertyValue(Value));
	if (!FMath::IsFinite(Result)) { Error = TEXT("Non-finite table value."); return false; }
	Out = Result;
	return true;
}

bool UDreamSkillNumbers::SampleCurve(FName Asset, double Input, double& Out, FString& Error) const
{
	const UCurveFloat* Curve = Curves.FindRef(Asset);
	if (!IsInGameThread() || !IsValid(Curve) || !Curve->FloatCurve.GetNumKeys() || !FMath::IsFinite(Input) || FMath::Abs(Input) > MAX_flt)
	{
		Error = TEXT("Missing curve, empty keys or invalid input: ") + Asset.ToString();
		return false;
	}
	const float Result = Curve->GetFloatValue(float(Input));
	if (!FMath::IsFinite(Result)) { Error = TEXT("Non-finite curve value."); return false; }
	Out = Result;
	return true;
}

FDreamSkillCalculation::FDreamSkillCalculation(const FDreamSkillRequest& In, const UDreamSkillNumbers* Bindings,
	const TMap<FName, float>& Captured, int64 ExecutionMs, double Fps)
	: Request(In), Numbers(Bindings), Attributes(Captured), Elapsed(ExecutionMs / 1000.0)
{
	Context.FrameRate = Fps;
	Context.DurationSeconds = In.Action() ? In.Action()->DurationMs / 1000.0 : 0;
	Context.Resolve = [this](FName Name, FDreamSkillValue& Value, FString& Error) { return Resolve(Name, Value, Error); };
	if (IsValid(Numbers))
	{
		Context.Table = [this](FName Id, double Row, FName Column, double& Out, FString& Error)
		{
			return Numbers->ReadCell(Id, Row, Column, Out, Error);
		};
		Context.Curve = [this](FName Id, double Input, double& Out, FString& Error)
		{
			return Numbers->SampleCurve(Id, Input, Out, Error);
		};
		Context.Call = Numbers->Call;
	}
}

bool FDreamSkillCalculation::Evaluate(const FString& Text, FDreamSkillValue& Out, FString& Error)
{
	if (!IsInGameThread() || !Request.Action()) { Error = TEXT("Expected an action on the game thread."); return false; }
	return FDreamSkillExpression::Evaluate(Text, Context, Out, Error);
}

bool FDreamSkillCalculation::Resolve(FName Key, FDreamSkillValue& Out, FString& Error)
{
	using U = EDreamSkillUnit;
	if (const auto* Known = Cache.Find(Key)) { Out = *Known; return true; }
	auto Number = [&](double Value, U Unit = U::Scalar)
	{
		if (!FMath::IsFinite(Value)) { Error = TEXT("Non-finite value for ") + Key.ToString(); return false; }
		Out = {};
		Out.Number = Value;
		Out.Unit = Unit;
		return true;
	};
	if (Key == TEXT("Level")) { return Number(Numbers ? Numbers->Level : 1); }
	if (Key == TEXT("Execution.Elapsed")) { return Number(Elapsed, U::Time); }

	const FString Path = Key.ToString();
	const bool bParam = Path.StartsWith(TEXT("Params."));
	const bool bSnapshot = Path.StartsWith(TEXT("Snapshot."));
	if (bParam || bSnapshot)
	{
		const FName Name(*Path.Mid(bParam ? 7 : 9));
		const FString* Formula = bParam ? Request.Definition->Parameters.Find(Name) : Request.Action()->Snapshot.Find(Name);
		if (!Formula || Visiting.Contains(Key) || Visiting.Num() >= 48)
		{
			Error = TEXT("Unknown, recursive or too deeply nested binding: ") + Path;
			return false;
		}
		Visiting.Add(Key);
		ON_SCOPE_EXIT { Visiting.Remove(Key); };
		FDreamSkillValue Value;
		FString Cause;
		if (!Evaluate(*Formula, Value, Cause))
		{
			Error = Path + TEXT(": ") + Cause;
			return false;
		}
		if (bParam)
		{
			const FName Type = Request.Definition->ParameterTypes.FindRef(Name);
			const bool bMatches = (Type == TEXT("Float") && Value.Unit == U::Scalar)
				|| (Type == TEXT("Int") && Value.Unit == U::Scalar && Value.Number >= MIN_int32 &&
					Value.Number <= MAX_int32 && FMath::FloorToDouble(Value.Number) == Value.Number)
				|| (Type == TEXT("Time") && Value.Unit == U::Time)
				|| (Type == TEXT("Distance") && Value.Unit == U::Distance)
				|| (Type == TEXT("Speed") && Value.Unit == U::Speed)
				|| (Type == TEXT("Bool") && Value.Unit == U::Bool)
				|| ((Type == TEXT("Tag") || Type == TEXT("Name")) && Value.Unit == U::Name);
			if (!bMatches)
			{
				Error = Path + TEXT(" does not match declared type ") + Type.ToString();
				return false;
			}
		}
		Cache.Add(Key, Value);
		Out = Value;
		return true;
	}
	if (const auto* Captured = Attributes.Find(Key)) { return Number(*Captured); }
	if (Path.StartsWith(TEXT("Caster.")))
	{
		if (const auto* Captured = Attributes.Find(FName(*Path.Mid(7)))) { return Number(*Captured); }
		if (Key == TEXT("Caster.HP") && Request.Context.HP >= 0) { return Number(Request.Context.HP); }
		if (Key == TEXT("Caster.MaxHP") && Request.Context.MaxHP > 0) { return Number(Request.Context.MaxHP); }
	}
	if (Numbers)
	{
		if (const auto* Bound = Numbers->Variables.Find(Key)) { Out = *Bound; return true; }
	}
	Error = TEXT("Unbound value: ") + Path;
	return false;
}

bool FDreamSkillCalculation::CaptureAction(TMap<FName, float>& Out, FString& Error)
{
	if (!IsInGameThread() || !Request.Action()) { Error = TEXT("Missing active action."); return false; }
	auto Result = Attributes;
	for (const auto& Pair : Request.Action()->Snapshot)
	{
		const FString Path = TEXT("Snapshot.") + Pair.Key.ToString();
		FDreamSkillValue Value;
		if (Path.Len() >= NAME_SIZE || !Resolve(FName(*Path), Value, Error)) { return false; }
		if (Value.Unit == EDreamSkillUnit::Name || !FMath::IsFinite(Value.Number) || FMath::Abs(Value.Number) > MAX_flt)
		{
			Error = TEXT("Expected a finite numeric snapshot: ") + Path;
			return false;
		}
		Result.Add(FName(*Path), float(Value.Number));
		if (!Attributes.Contains(Pair.Key)) { Result.Add(Pair.Key, float(Value.Number)); }
	}
	Result.Add(TEXT("Level"), float(Numbers ? Numbers->Level : 1));
	Out = MoveTemp(Result);
	return true;
}

bool FDreamSkillCalculation::Power(const FString& Text, float& Out, FString& Error)
{
	FDreamSkillValue Value;
	if (!Evaluate(Text, Value, Error)) { return false; }
	if (Value.Unit != EDreamSkillUnit::Scalar || !FMath::IsFinite(Value.Number) || FMath::Abs(Value.Number) > MAX_flt)
	{
		Error = TEXT("Power requires a finite scalar.");
		return false;
	}
	Out = float(Value.Number);
	return true;
}
