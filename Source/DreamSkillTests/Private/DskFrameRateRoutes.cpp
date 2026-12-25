// Copyright DreamMoon. All Rights Reserved.

#include "DskFrameRateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && DSK_WITH_TREE

#include "DreamSkillComponent.h"
#include "DreamSkillRouter.h"
#include "DskHostTests.h"
#include "DskTestWorld.h"
#include "Misc/ScopeExit.h"
#include "StateTree.h"

namespace UE::DreamSkill::Tests::Rate
{
	bool RunRoutes(FAutomationTestBase& Test, UDreamSkillSet& Set, UStateTree& Tree, int32 Full,
		TConstArrayView<int32> Times, FResult& Result)
	{
		FDskTestWorld Fixture;
		if (!Fixture.Open(Test)) { return false; }
		auto* Host = NewObject<UDreamSkillComponent>(Fixture.Fighter);
		auto* Router = NewObject<UDreamSkillRouter>(Fixture.Fighter);
		Host->RegisterComponent();
		Router->RegisterComponent();
		ON_SCOPE_EXIT
		{
			Router->Shutdown();
			Host->Unequip();
		};
		auto* Backend = NewObject<UDskAsyncTestBackend>(Host);
		FString Error;
		if (!Host->Equip(&Set, Backend, Error) || !Router->Start(Host, &Set, &Tree, Error))
		{
			Test.AddError(TEXT("Rate graph failed: ") + Error);
			return false;
		}

		const auto* Blade = Set.FindSkill(TEXT("Edge"));
		const auto* Cut = Blade ? Blade->FindAction(TEXT("Cut1")) : nullptr;
		const auto* Chain = Cut ? Cut->FindWindow(TEXT("Chain")) : nullptr;
		if (!Chain || Chain->StartMs < 80 || Times.Num() < 2) { Test.AddError(TEXT("Missing chain fixture.")); return false; }

		int64 Base = 0;
		auto At = [&](int32 Local, FName Expected)
		{
			const bool bStepped = Router->Step(Base + Local);
			const bool bOk = bStepped && Router->State() == Expected && Router->Observed() == Expected;
			if (!bOk)
			{
				Test.AddError(FString::Printf(TEXT("%s, %s at %lld: expected %s, router %s, observed %s. %s"),
					*Result.Name, *Set.SetId.ToString(), Base + Local, *Expected.ToString(), *Router->State().ToString(),
					*Router->Observed().ToString(), *Router->LastError()));
			}
			return bOk;
		};
		auto Finish = [&]
		{
			if (!At(3000, TEXT("Idle"))) { return false; }
			Base += 4000;
			++Result.Branches;
			return true;
		};
		// Exercise adjacent half-open release windows on a late frame and at the exact
		// boundary. All trigger timestamps are independent of the dispatch cadence.
		for (const int32 Release : { Full - 1, Full, Full + 1 })
		{
			const int32 Prior = Router->ConsumedInputs();
			if (!Router->Push(TEXT("IA_Fire"), Base) || !At(0, TEXT("Gun.Aim"))) { return false; }
			for (const int32 Time : Times)
			{
				if (Time < Release)
				{
					if (!At(Time, TEXT("Gun.Aim"))) { return false; }
					continue;
				}
				const auto Id = Router->Push(TEXT("IA_Fire.Released"), Base + Release);
				const int32 Dispatch = FMath::Max(Time, Full + 1);
				if (!Id || !At(Dispatch, Release < Full ? FName(TEXT("Gun.Shot")) : FName(TEXT("Gun.Slug")))) { return false; }
				Test.TestTrue(TEXT("Release timestamp and command retained across the window boundary"),
					Router->ConsumedInputs() == Prior + 2 && !Router->Trace().IsEmpty() &&
					Router->Trace().Last().InputAt == Base + Release && Router->Trace().Last().CommandId == Id);
				break;
			}
			if (!Finish()) { return false; }
		}

		// A quick tap sends both edges before the first sampled tick. One transition per
		// dispatch still applies. The uniquely paired release survives into the fresh action.
		const int32 Before = Router->ConsumedInputs();
		const auto Down = Router->Push(TEXT("IA_Fire"), Base);
		const auto Up = Router->Push(TEXT("IA_Fire.Released"), Base + 1);
		if (!Down || !Up || !At(Times[0], TEXT("Gun.Aim")) || !At(Times[1], TEXT("Gun.Shot"))) { return false; }
		Test.TestTrue(TEXT("Tap consumed once per edge"), Router->ConsumedInputs() == Before + 2 &&
			Router->Trace().Last().CommandId == Up && !Router->Push(TEXT("IA_Fire.Released"), Base + Times[1]));
		if (!Finish()) { return false; }

		// Buffer through a long frame. A press exactly one lifetime before opening is expired.
		for (bool bEarly : { false, true })
		{
			const int32 Prior = Router->ConsumedInputs();
			if (!Router->Push(TEXT("IA_Blade"), Base) || !At(0, TEXT("Edge.Cut1"))) { return false; }
			const int32 AtMs = Chain->StartMs - (bEarly ? Set.InputBufferMs : 80);
			bool bQueued = false;
			for (const int32 Time : Times)
			{
				if (!bQueued && Time >= AtMs)
				{
					bQueued = Router->Push(TEXT("IA_Blade"), Base + AtMs) != 0;
					if (!bQueued) { return false; }
				}
				if (Time < Chain->StartMs) { if (!At(Time, TEXT("Edge.Cut1"))) { return false; } continue; }
				if (!At(Time, bEarly ? FName(TEXT("Edge.Cut1")) : FName(TEXT("Edge.Cut2")))) { return false; }
				if (!bEarly) { Result.ComboMs = Time; }
				Test.TestTrue(TEXT("Buffer expiry is exclusive"), Router->ConsumedInputs() == Prior + (bEarly ? 1 : 2));
				break;
			}
			if (!Finish()) { return false; }
		}
		return !Test.HasAnyErrors();
	}
}
#endif
