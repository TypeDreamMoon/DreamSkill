// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSimulation.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Simulation
{
	using FStep = FDreamSkillSimStep;
	using FFrame = FDreamSkillSimFrame;

	// A small unregistered data asset. No world, compiler, fixture or test backend.
	static UDreamSkillSet* MakeSet()
	{
		auto* Set = NewObject<UDreamSkillSet>();
		Set->SetId = TEXT("Sim");
		Set->Inputs.Add(TEXT("IA_Test"), TEXT("Input.Test"));
		Set->InputBufferMs = 180;
		auto* Asset = NewObject<UDreamSkillAsset>(Set);
		Set->Skills.Add(TEXT("Blade"), Asset);
		auto& Skill = Asset->Definition;
		Skill.SkillId = TEXT("Twin");
		Skill.Entry = TEXT("One");
		Skill.CooldownMs = 1000;
		Skill.Cost.Add(TEXT("Energy"), 2.f);
		auto& One = Skill.Actions.AddDefaulted_GetRef();
		One.Id = Skill.Entry;
		One.DurationMs = 700;
		One.Cost.Add(TEXT("Energy"), 3.f);
		auto& Window = One.Windows.AddDefaulted_GetRef();
		Window.Id = TEXT("Chain");
		Window.StartMs = 420;
		Window.EndMs = 620;
		auto& Two = Skill.Actions.AddDefaulted_GetRef();
		Two.Id = TEXT("Two");
		Two.DurationMs = 100;
		Two.Cost.Add(TEXT("Energy"), 1.f);

		auto Add = [&](FName From, FName Name, FName To, FName Trigger)
		{
			auto& Route = Set->Routes.AddDefaulted_GetRef();
			Route.From = From;
			Route.StableId = FGuid(0, 0, 0, Set->Routes.Num());
			Route.Edge.Id = Name;
			Route.Edge.Trigger = Trigger;
			Route.Edge.Target = To;
			Route.Edge.SourceFile = TEXT("Twin.dtr");
			Route.Edge.SourceLine = 10 + Set->Routes.Num();
		};
		Add(TEXT("Idle"), TEXT("Start"), TEXT("Blade.One"), TEXT("Input.Test"));
		Add(TEXT("Blade.One"), TEXT("Next"), TEXT("Blade.Two"), TEXT("Input.Test"));
		Set->Routes.Last().Edge.Window = TEXT("Chain");
		Add(TEXT("Blade.One"), TEXT("Death"), TEXT("Dead"), TEXT("Combat.Death"));
		return Set;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSimLedger, "DreamSkill.Simulation.Ledger",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSimLedger::RunTest(const FString&)
	{
		TStrongObjectPtr<UDreamSkillSet> Set(MakeSet());
		TArray<FStep> Steps;
		for (int32 Ms : {0, 300, 420, 450, 550, 800, 1000})
		{
			auto& Step = Steps.AddDefaulted_GetRef();
			Step.Now = Ms;
			if (Ms == 0 || Ms == 300 || Ms == 800 || Ms == 1000) { Step.Commands.Add(TEXT("IA_Test")); }
		}
		Steps[0].Resources.Add(TEXT("Energy"), 10.f);
		Steps[2].BeforeCommit.Add(TEXT("Energy"), 0.f);
		Steps[3].Resources.Add(TEXT("Energy"), 6.f);
		TArray<FFrame> A, B;
		FString Error;
		if (!FDreamSkillSimulation::Replay(*Set, Steps, A, Error) || !FDreamSkillSimulation::Replay(*Set, Steps, B, Error))
		{
			AddError(Error);
			return false;
		}
		if (!TestEqual(TEXT("One observation per round"), A.Num(), Steps.Num())) { return false; }
		TestEqual(TEXT("Repeatable, including command IDs"), FDreamSkillSimulation::FirstDifference(A, B, Error), INDEX_NONE);
		TestTrue(TEXT("Skill plus action cost"), A[0].Resources.FindRef(TEXT("Energy")) == 5.f && A[0].Commits == 1);
		TestTrue(TEXT("Buffered command"), A[1].Submitted.Num() == 1 && A[1].CommandId == 0 && A[1].Consumed == 1);
		TestTrue(TEXT("Commit-time failure preserves action, command and external edit"), A[2].Reason == TEXT("Cost")
			&& A[2].Resources.FindRef(TEXT("Energy")) == 0.f && A[2].Execution == 1 && A[2].Generation == 1
			&& A[2].Consumed == 1 && A[2].LocalMs == 420 && A[2].OpenWindows.Contains(TEXT("Chain")));
		TestTrue(TEXT("Internal retry spends only action cost"), A[3].CommandId == A[2].CommandId && A[3].InputAt == 300
			&& A[3].State == TEXT("Blade.Two") && A[3].Execution == 1 && A[3].Generation == 2 && A[3].Commits == 1
			&& A[3].Consumed == 2 && A[3].Resources.FindRef(TEXT("Energy")) == 5.f && A[3].Cooldowns.FindRef(TEXT("Twin")) == 550);
		TestTrue(TEXT("Cooldown bounds"), A[4].State == TEXT("Idle") && A[5].Reason == TEXT("Cooldown")
			&& A[6].Execution == 2 && A[6].Generation == 1 && A[6].Commits == 2 && A[6].Resources.FindRef(TEXT("Energy")) == 0.f);
		B[2].Cooldowns.FindChecked(TEXT("Twin")) += 1;
		TestEqual(TEXT("Exact by default"), FDreamSkillSimulation::FirstDifference(A, B, Error), 2);
		TestEqual(TEXT("Optional cooldown tolerance"), FDreamSkillSimulation::FirstDifference(A, B, Error, 1), INDEX_NONE);
		B[3].Generation = 3;
		B.Pop();
		TestEqual(TEXT("Generation divergence before missing frame"), FDreamSkillSimulation::FirstDifference(A, B, Error, 1), 3);
		TestTrue(TEXT("Previous common event and source"), Error.Contains(TEXT("previous=420ms")) && Error.Contains(TEXT("Twin.dtr:12")));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSimLimits, "DreamSkill.Simulation.Boundaries",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSimLimits::RunTest(const FString&)
	{
		TStrongObjectPtr<UDreamSkillSet> Set(MakeSet());
		TArray<FStep> Steps;
		Steps.SetNum(3);
		Steps[0].Commands.Add(TEXT("IA_Test"));
		Steps[0].Resources.Add(TEXT("Energy"), 10.f);
		Steps[1].Commands.Add(TEXT("Input.Test"));
		TArray<FFrame> Out;
		FString Error;
		auto Run = [&]()
		{
			if (FDreamSkillSimulation::Replay(*Set, Steps, Out, Error)) { return true; }
			AddError(Error);
			return false;
		};
		for (int32 Ms : {240, 241, 419, 420, 619, 620})
		{
			Steps[1].Now = Ms;
			Steps[2].Now = FMath::Max(Ms, 420);
			if (!Run()) { return false; }
			TestEqual(FString::Printf(TEXT("Input at %d ms"), Ms), Out.Last().State,
				FName(Ms > 240 && Ms < 620 ? TEXT("Blade.Two") : TEXT("Blade.One")));
		}
		Steps[1].Now = Steps[2].Now = 420;
		Steps[1].Commands.Add(TEXT("Combat.Death"));
		if (!Run()) { return false; }
		TestTrue(TEXT("Interrupt wins"), Out[1].Candidates == 2 && Out[2].State == TEXT("Dead") && Out[2].Execution == 0);
		Steps[1].Commands.Pop();
		Steps[1].Reject = TEXT("ProjectRejected");
		if (!Run()) { return false; }
		TestTrue(TEXT("One-round veto"), Out[1].Reason == TEXT("ProjectRejected") && Out[2].State == TEXT("Blade.Two"));
		Steps[2].Now = 419;
		TestFalse(TEXT("No rewinding"), FDreamSkillSimulation::Replay(*Set, Steps, Out, Error));
		TestTrue(TEXT("No partial success"), Out.IsEmpty() && !Error.IsEmpty());
		Steps[2].Now = 421;
		Set->Routes[1].Edge.Guard = TEXT("UnknownPredicate()");
		TestFalse(TEXT("No silent success for unknown guard"), FDreamSkillSimulation::Replay(*Set, Steps, Out, Error));
		TestTrue(TEXT("Explicit unsupported diagnostic"), Error.Contains(TEXT("Unsupported guard")));
		return !HasAnyErrors();
	}
}
#endif
