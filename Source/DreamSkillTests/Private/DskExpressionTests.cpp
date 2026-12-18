// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillExpression.h"
#include "Misc/AutomationTest.h"
#include <limits>

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::ExpressionTests
{
	using EUnit = EDreamSkillUnit;
	using FValue = FDreamSkillValue;
	using FContext = FDreamSkillExpressionContext;

	static void Expect(FAutomationTestBase& Test, const FContext& Context, const FString& Source, EUnit Unit, double Number)
	{
		FString Error;
		FValue Out;
		if (!FDreamSkillExpression::Evaluate(Source, Context, Out, Error))
		{
			Test.AddError(Source + TEXT(" - ") + Error);
			return;
		}
		Test.TestTrue(*Source, Error.IsEmpty() && Out.Unit == Unit && FMath::IsNearlyEqual(Out.Number, Number, 1.e-9));
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskExpressionUnits, "DreamSkill.Core.Expression.Units",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskExpressionUnits::RunTest(const FString& Parameters)
	{
		FContext Context;
		Context.FrameRate = 60;
		Context.DurationSeconds = 2.5;
		Expect(*this, Context, TEXT("1s + 500ms - 30f"), EUnit::Time, 1);
		Expect(*this, Context, TEXT("40% / 250ms"), EUnit::Scalar, 4);
		Expect(*this, Context, TEXT("2 * 4800cm/s * 50ms"), EUnit::Distance, 480);
		Expect(*this, Context, TEXT("500ms * (300cm / 2s)"), EUnit::Distance, 75);
		Expect(*this, Context, TEXT("450cm / 1.5s"), EUnit::Speed, 300);
		Expect(*this, Context, TEXT("450cm / 300cm/s"), EUnit::Time, 1.5);
		Expect(*this, Context, TEXT("Min(Max(-3cm, 2cm), 5cm)"), EUnit::Distance, 2);
		Expect(*this, Context, TEXT("Clamp(200ms, 1s, 3s)"), EUnit::Time, 1);
		Expect(*this, Context, TEXT("20 - 8 / 2 / 2 * 3 + -1"), EUnit::Scalar, 13);
		Expect(*this, Context, TEXT("!false && 500ms <= 1s == true || false"), EUnit::Bool, 1);
		Expect(*this, Context, TEXT("true || false && false"), EUnit::Bool, 1);
		Expect(*this, Context, TEXT("2 >= 2 && 1 != 2 && 1 < 2"), EUnit::Bool, 1);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskExpressionBindings, "DreamSkill.Core.Expression.Bindings",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskExpressionBindings::RunTest(const FString& Parameters)
	{
		FContext Context;
		int32 Reads = 0;
		Context.Resolve = [&](FName Id, FValue& Value, FString&)
		{
			++Reads;
			if (Id == TEXT("Level")) { Value.Number = 1; }
			else if (Id == TEXT("Caster.Attack")) { Value.Number = 100; }
			else if (Id == TEXT("Execution.Elapsed")) { Value = { 0.9, EUnit::Time }; }
			else if (Id == TEXT("Params.Full")) { Value = { 1.5, EUnit::Time }; }
			else if (Id == TEXT("Event.Target") || Id == TEXT("Self")) { Value = { 0, EUnit::Name, TEXT("Hero") }; }
			else if (Id == TEXT("State.Dead")) { Value = { 0, EUnit::Name, Id }; }
			else { return false; }
			return true;
		};
		Context.Table = [&](FName Asset, double Row, FName Column, double& Number, FString&)
		{
			++Reads;
			Number = 2.4;
			return Asset == TEXT("DT_SkillRank") && Row == 1 && Column == TEXT("FrostScale");
		};
		Context.Curve = [&](FName Asset, double Input, double& Number, FString&)
		{
			++Reads;
			Number = 1.5 + (Input - 0.5) * 2;
			return Asset == TEXT("CV_BowPower") && Input >= 0.5 && Input <= 1;
		};
		Context.Call = [&](FName Id, TConstArrayView<FValue> Args, FValue& Out, FString&)
		{
			++Reads;
			if (Id == TEXT("Double") && Args.Num() == 1 && Args[0].Unit == EUnit::Scalar)
			{
				Out.Number = 2 * Args[0].Number;
				return true;
			}
			Out = { 0, EUnit::Bool };
			return Id == TEXT("HasTag") && Args.Num() == 2 && Args[0].Name == TEXT("Hero") && Args[1].Name == TEXT("State.Dead");
		};
		Expect(*this, Context, TEXT("Caster . Attack * Table(DT_SkillRank, Level, FrostScale)"), EUnit::Scalar, 240);
		Expect(*this, Context, TEXT("Caster.Attack * Curve(CV_BowPower, Clamp(Execution.Elapsed / Params.Full, 0, 1))"), EUnit::Scalar, 170);
		Expect(*this, Context, TEXT("Double(Double(3) + Min(7, 2))"), EUnit::Scalar, 16);
		Expect(*this, Context, TEXT("Event.Target == Self && !HasTag(Self, State.Dead)"), EUnit::Bool, 1);
		Reads = 0;
		Expect(*this, Context, TEXT("true || (Unknown > 0 && Double(1) > 0)"), EUnit::Bool, 1);
		Expect(*this, Context, TEXT("false && Table(Missing, 1, Field) / Curve(NoCurve, 0) > 0"), EUnit::Bool, 0);
		Expect(*this, Context, TEXT("true || 1 / 0 > 0"), EUnit::Bool, 1);
		TestEqual(TEXT("Skipped branches perform no project lookups"), Reads, 0);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskExpressionFailures, "DreamSkill.Core.Expression.Failures",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskExpressionFailures::RunTest(const FString& Parameters)
	{
		FContext Context;
		Context.Resolve = [&](FName Id, FValue& Out, FString& Reason)
		{
			if (Id == TEXT("Loop")) { return FDreamSkillExpression::Evaluate(TEXT("Loop"), Context, Out, Reason); }
			if (Id == TEXT("Huge")) { Out.Number = MAX_dbl; return true; }
			if (Id == TEXT("Broken")) { Out.Number = std::numeric_limits<double>::quiet_NaN(); return true; }
			if (Id == TEXT("NotBool")) { Out = { 2, EUnit::Bool }; return true; }
			Reason = TEXT("Missing binding");
			return false;
		};
		const auto Reject = [&](const FString& Source, const TCHAR* Detail = TEXT("character"))
		{
			FString Error;
			FValue Out{ 7, EUnit::Distance };
			TestTrue(*FString::Printf(TEXT("Reject '%s' without publishing a partial value"), *Source),
				!FDreamSkillExpression::Evaluate(Source, Context, Out, Error)
				&& Error.Contains(Detail) && Out.Number == 7 && Out.Unit == EUnit::Distance);
		};
		for (const TCHAR* Source : { TEXT(""), TEXT("1s + 3cm"), TEXT("2s * 3s"), TEXT("1 / 2s"), TEXT("1s == 1"),
			TEXT("1 || true"), TEXT("true && 1"), TEXT("!1"), TEXT("-false"), TEXT("true < false"), TEXT("1f"), TEXT("20%"),
			TEXT("1MS"), TEXT("1.2.3"), TEXT("1."), TEXT("foo = 1"), TEXT("1 2"), TEXT("1 +"), TEXT("true || (2 + )"),
			TEXT("Clamp(0, 2, 1)"), TEXT("Min(1, 1s)"), TEXT("Max(1)"), TEXT("Max(2,)"), TEXT("Curve(CV, 1s)"),
			TEXT("Table(12, 1, Power)"), TEXT("Table(DT, 1, Column)"), TEXT("UnknownCall()"), TEXT("NotBool") })
		{
			Reject(Source);
		}
		Reject(TEXT("1 + 6 / 0"), TEXT("character 7"));
		Reject(TEXT("1 + Missing"), TEXT("Missing binding"));
		Reject(TEXT("Huge * 2"), TEXT("Non-finite"));
		Reject(TEXT("Broken"), TEXT("Non-finite"));
		Reject(FString::ChrN(100, TEXT('!')) + TEXT("false"), TEXT("nesting limit"));
		Reject(TEXT("Loop"), TEXT("nesting limit"));
		Expect(*this, Context, TEXT("4 / 2"), EUnit::Scalar, 2);
		return !HasAnyErrors();
	}
}
#endif
