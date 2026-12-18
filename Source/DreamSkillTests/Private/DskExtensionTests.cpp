// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillExtension.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Extensions
{
	using EUnit = EDreamSkillUnit;
	using EDomain = EDreamSkillExtensionDomain;
	using FValue = FDreamSkillValue;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskExtensionNative, "DreamSkill.Extension.Native",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskExtensionNative::RunTest(const FString& Parameters)
	{
		FDreamSkillExtensionRegistry Registry;
		FDreamSkillExtensionSpec Spec{TEXT("Combat.射程"), 1, {EUnit::Speed, EUnit::Time}, EUnit::Distance};
		FString Error;
		int32 Calls = 0;
		const auto Range = [&Calls](TConstArrayView<FValue> Args, FValue& Out, FString& Reason)
		{
			++Calls;
			Out = {Args[0].Number * Args[1].Number, EUnit::Distance};
			return true;
		};
		const FGuid First = Registry.Register(Spec, Range, Error);
		if (!TestTrue(TEXT("Register a native function"), First.IsValid() && Error.IsEmpty())) { return false; }
		TestFalse(TEXT("Duplicate ID"), Registry.Register(Spec, Range, Error).IsValid());
		TestTrue(TEXT("Duplicate names the exact ID"), Error.Contains(TEXT("Combat.射程@1")));
		const auto* Signature = Registry.Find(Spec.Name, 1);
		TestTrue(TEXT("Published signature"), Signature && Signature->Inputs == Spec.Inputs && Signature->Output == EUnit::Distance);

		FDreamSkillExpressionContext Context;
		FValue Result;
		const auto Eval = [&](const TCHAR* Expr) { return FDreamSkillExpression::Evaluate(Expr, Context, Result, Error); };
		const TCHAR* Source = TEXT("Combat.射程(120cm/s, 500ms)");
		Context.Call = Registry.Bind(EDomain::Simulation);
		TestFalse(TEXT("No implicit simulation"), Eval(Source));
		TestTrue(TEXT("Unmodeled capability and version"), Error.Contains(TEXT("Combat.射程@1")) && Error.Contains(TEXT("simulation")));
		Context.Call = Registry.Bind(EDomain::Runtime);
		TestFalse(TEXT("Wrong units"), Eval(TEXT("Combat.射程(120, 500ms)")));
		TestFalse(TEXT("Wrong count"), Eval(TEXT("Combat.射程(120cm/s)")));
		TestEqual(TEXT("Rejected calls never invoke provider"), Calls, 0);
		TestTrue(TEXT("Canonical units"), Eval(Source) && Result.Number == 60.0 && Result.Unit == EUnit::Distance);

		Spec.Version = 2;
		Spec.Domains |= EDomain::Simulation;
		const FGuid Second = Registry.Register(Spec, [](TConstArrayView<FValue> Args, FValue& Out, FString&)
		{
			Out = {Args[0].Number * Args[1].Number + 20.0, EUnit::Distance};
			return true;
		}, Error);
		TestTrue(TEXT("Versions coexist"), Second.IsValid() && Eval(Source) && Result.Number == 60.0);
		TMap<FName, int32> Versions;
		Versions.Add(Spec.Name, 2);
		Context.Call = Registry.Bind(EDomain::Simulation, Versions);
		TestTrue(TEXT("Select v2 simulation"), Eval(Source) && Result.Number == 80.0);
		TestTrue(TEXT("Remove v2"), Registry.Unregister(Second) && !Registry.Find(Spec.Name, 2));
		TestTrue(TEXT("Re-register the same ID"), Registry.Register(Spec, Range, Error).IsValid());
		TestFalse(TEXT("Stale token cannot remove replacement"), Registry.Unregister(Second));
		TestFalse(TEXT("Old binding never reaches replacement"), Eval(Source));
		TestTrue(TEXT("No fallback, result unchanged"), Error.Contains(TEXT("Combat.射程@2")) && Result.Number == 80.0);
		Context.Call = Registry.Bind(EDomain::Runtime, Versions);
		TestTrue(TEXT("New binding sees replacement"), Eval(Source) && Result.Number == 60.0);
		Versions.Add(Spec.Name, 3);
		Context.Call = Registry.Bind(EDomain::Runtime, Versions);
		TestFalse(TEXT("Missing version"), Eval(Source));
		TestTrue(TEXT("Exact missing ID"), Error.Contains(TEXT("Combat.射程@3")));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskExtensionFailure, "DreamSkill.Extension.Rejection",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskExtensionFailure::RunTest(const FString& Parameters)
	{
		FDreamSkillExpressionContext Context;
		FString Error;
		FValue Value{17.0};
		const auto Call = [&]() { return Context.Call(TEXT("Test.Flag"), {}, Value, Error); };
		{
			FDreamSkillExtensionRegistry Registry;
			FDreamSkillExtensionSpec Spec{TEXT("Test.Flag"), 1, {}, EUnit::Bool};
			const auto Invalid = [](TConstArrayView<FValue>, FValue& Out, FString&)
			{
				Out = {2.0, EUnit::Bool};
				return true;
			};
			for (FName Name : {FName(TEXT("Test..Flag")), FName(TEXT("Clamp")), FName()})
			{
				auto Bad = Spec;
				Bad.Name = Name;
				TestFalse(TEXT("Invalid or reserved name"), Registry.Register(Bad, Invalid, Error).IsValid());
			}
			TestFalse(TEXT("No arbitrary Blueprint object"), Registry.RegisterBlueprint(Spec, nullptr, Error).IsValid());
			const FGuid Token = Registry.Register(Spec, Invalid, Error);
			Context.Call = Registry.Bind(EDomain::Runtime);
			TestFalse(TEXT("Invalid boolean output"), Call());
			TestTrue(TEXT("No partial result"), Error.Contains(TEXT("return value")) && Value.Number == 17.0);
			TestTrue(TEXT("Remove invalid provider"), Registry.Unregister(Token));

			FGuid Self;
			Self = Registry.Register(Spec, [&](TConstArrayView<FValue>, FValue& Out, FString&)
			{
				Registry.Unregister(Self);
				Out = {1.0, EUnit::Bool};
				return true;
			}, Error);
			Context.Call = Registry.Bind(EDomain::Runtime);
			TestFalse(TEXT("Revoked during execution"), Call());
			TestTrue(TEXT("Revoked result discarded"), !Registry.Find(Spec.Name, 1) && Value.Number == 17.0);
			TestTrue(TEXT("Register before shutdown"), Registry.Register(Spec, Invalid, Error).IsValid());
			Context.Call = Registry.Bind(EDomain::Runtime);
		}
		TestFalse(TEXT("No call after registry destruction"), Call());
		TestTrue(TEXT("Expired binding reports a missing ID"), Error.Contains(TEXT("Missing")) && Value.Number == 17.0);
		return !HasAnyErrors();
	}
}
#endif
