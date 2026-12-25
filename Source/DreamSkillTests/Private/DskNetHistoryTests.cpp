// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillNetHistory.h"
#include "DreamSkillNetClock.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillArbitration.h"
#include "Misc/AutomationTest.h"

namespace UE::DreamSkill::Tests::NetHistory
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskNetInputClock, "DreamSkill.Net.Prediction.InputClock",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDskNetInputClock::RunTest(const FString&)
	{
		FDreamSkillNetClock Clock;
		const auto A = FGuid::NewGuid(), B = FGuid::NewGuid();
		TestEqual(TEXT("No owner snapshot"), Clock.Request({}, 5.), uint32(0));
		TestFalse(TEXT("Early ownership alone cannot start input"), Clock.Ready(1000, 5.));
		const auto First = Clock.Request(A, 5.);
		TestTrue(TEXT("Warm-up requested"), First != 0);
		TestEqual(TEXT("Limit repeated startup ticks"), Clock.Request(A, 5.1), uint32(0));
		TestFalse(TEXT("Reject overly delayed clock response"), Clock.Receive(A, First, 18000, 1000, 5.49));
		const auto Retry = Clock.Request(A, 5.5);
		TestTrue(TEXT("Recover from a dropped sample"), Retry != 0 && Retry != First);
		TestFalse(TEXT("Out of order"), Clock.Receive(A, First, 18000, 1000, 5.58));
		TestFalse(TEXT("Wrong session"), Clock.Receive(B, Retry, 18000, 1000, 5.58));
		TestTrue(TEXT("Current sample"), Clock.Receive(A, Retry, 18000, 2000, 5.6));
		TestFalse(TEXT("Ignore a duplicate"), Clock.Receive(A, Retry, 20000, 1000, 5.61));
		TestTrue(TEXT("Input gate opens"), Clock.Ready(2010, 5.61));
		// Idle snapshot stamped at 17s. The client advanced 1.6s while the server advanced only 1s.
		TestEqual(TEXT("Fresh sample replaces idle extrapolation"), Clock.Estimate(2010, 17000, 400, TOptional<int64>(18610)), int64(18040));
		TestEqual(TEXT("GameState unavailable"), Clock.Estimate(2010, 17000, 400, {}), int64(18040));
		TestEqual(TEXT("Later action snapshot takes over"), Clock.Estimate(2050, 18080, 2040, {}), int64(18090));
		TestFalse(TEXT("Paused local clock cannot hold a ready sample"), Clock.Ready(2010, 6.));
		TestFalse(TEXT("World jump invalidates readiness"), Clock.Ready(2100, 5.61));
		TestTrue(TEXT("Next session has its own probe"), Clock.Request(B, 6.) != 0);
		TestFalse(TEXT("No carryover"), Clock.Ready(2010, 6.01));
		TestEqual(TEXT("No server time from a previous owner"), Clock.Estimate(1020, 50, 1010, {}), int64(60));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskNetServerSamples, "DreamSkill.Net.Prediction.ActionHistory",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDskNetServerSamples::RunTest(const FString&)
	{
		FDreamSkillNetHistory History;
		FDreamSkillActionHandle Handle{FGuid::NewGuid(), FGuid::NewGuid(), TEXT("Step"), 1, 1};
		History.Record(Handle, 500, 0);
		History.Record(Handle, 540, 80);
		History.Record(Handle, 560, 80);
		History.Record(Handle, 580, 100);
		TestEqual(TEXT("Scaled action sampled from two real clock points"), History.Sample(Handle, 600, 525, 100), 50);
		TestEqual(TEXT("Paused action cannot be sped up"), History.Sample(Handle, 600, 552, 100), 80);
		TestEqual(TEXT("Grace is opt-in"), History.Sample(Handle, 600, 540, 0), INDEX_NONE);
		TestEqual(TEXT("Network estimate caps request"), History.Sample(Handle, 600, 540, 59), INDEX_NONE);
		TestEqual(TEXT("Hard limit on grace"), History.Sample(Handle, 651, 500, MAX_int32), INDEX_NONE);
		TestEqual(TEXT("Future or unavailable input has no historical grant"), History.Sample(Handle, 600, 610, 100), INDEX_NONE);
		TestEqual(TEXT("No extrapolation after latest packet"), History.Sample(Handle, 600, 590, 100), INDEX_NONE);
		History.Record(Handle, 700, 190);
		TestEqual(TEXT("Long hitch cannot infer pose"), History.Sample(Handle, 710, 660, 100), INDEX_NONE);
		++Handle.Generation;
		TestEqual(TEXT("Old generation"), History.Sample(Handle, 720, 700, 120), INDEX_NONE);
		for (int32 I = 0; I < 200; ++I) { History.Record(Handle, 1000 + I, I); }
		TestEqual(TEXT("Recent history survives wrap"), History.Sample(Handle, 1200, 1140, 100), 140);
		TestEqual(TEXT("Evicted history denied"), History.Sample(Handle, 1200, 1130, 100), INDEX_NONE);
		History.Record(Handle, 1199, 180);
		TestEqual(TEXT("Discontinuity clears previous samples"), History.Sample(Handle, 1200, 1180, 100), INDEX_NONE);
		History.Clear();
		TestEqual(TEXT("Disconnect"), History.Sample(Handle, 1200, 1199, 100), INDEX_NONE);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskNetIngressHistory, "DreamSkill.Net.Prediction.IngressBudget",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDskNetIngressHistory::RunTest(const FString&)
	{
		FDreamSkillNetHistory History;
		FDreamSkillActionHandle Handle{FGuid::NewGuid(), FGuid::NewGuid(), TEXT("A1"), 1, 1};
		History.Record(Handle, 13880, 576);
		History.Record(Handle, 13904, 600);
		// 35 ms in transit, then a 16 ms server step. An early release still meets
		// the 47 ms measured network budget even though total elapsed time is 51 ms.
		auto Read = [&](int64 Now, int64 Ingress, int32 Network, int32 Limit)
		{
			return History.SampleQueued(Handle, Now, Ingress, 13888, Network, Limit);
		};
		TestEqual(TEXT("Transit excludes local scheduling"), Read(13939, 13923, 47, 120), 584);
		TestEqual(TEXT("Inclusive network and total limits"), Read(13939, 13923, 35, 51), 584);
		TestEqual(TEXT("Network budget missed by one"), Read(13939, 13923, 34, 120), INDEX_NONE);
		TestEqual(TEXT("Configured total limit missed by one"), Read(13939, 13923, 47, 50), INDEX_NONE);
		TestEqual(TEXT("Disabled before dispatch"), Read(13939, 13923, 47, 0), INDEX_NONE);
		TestEqual(TEXT("No ping at ingress"), Read(13939, 13923, 0, 120), INDEX_NONE);
		TestEqual(TEXT("Queue cannot exceed history continuity"), Read(14004, 13923, 47, 120), INDEX_NONE);
		TestEqual(TEXT("Inclusive queue edge"), Read(14003, 13923, 47, 120), 584);
		TestEqual(TEXT("Hard total limit inclusive"), Read(14038, 13980, 100, 250), 584);
		TestEqual(TEXT("Hard total limit exceeded"), Read(14039, 13980, 100, 250), INDEX_NONE);
		TestEqual(TEXT("Dispatch clock went backwards"), Read(13922, 13923, 47, 120), INDEX_NONE);
		TestEqual(TEXT("Future input at ingress"), Read(13939, 13887, 47, 120), INDEX_NONE);
		++Handle.Generation;
		TestEqual(TEXT("New action after ingress"), Read(13939, 13923, 47, 120), INDEX_NONE);
		--Handle.Generation;
		History.Clear();
		TestEqual(TEXT("Session retired before dispatch"), Read(13939, 13923, 47, 120), INDEX_NONE);
		History.Record(Handle, 13808, 504);
		History.Record(Handle, 13889, 585);
		TestEqual(TEXT("Still no interpolation across a hitch"), Read(13939, 13923, 47, 120), INDEX_NONE);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskNetLateArbitration, "DreamSkill.Net.Prediction.LateWindow",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDskNetLateArbitration::RunTest(const FString&)
	{
		FDreamSkillAction Action;
		Action.Id = TEXT("Draw");
		Action.DurationMs = 800;
		for (int32 I = 0; I < 2; ++I)
		{
			auto& Window = Action.Windows.AddDefaulted_GetRef();
			Window.Id = I ? TEXT("Charged") : TEXT("Quick");
			Window.StartMs = I ? 150 : 0;
			Window.EndMs = I ? 800 : 150;
			Window.Kind = TEXT("combo");
		}
		FDreamSkillArbitration Frame;
		Frame.State = TEXT("Bow.Draw");
		Frame.Action = &Action;
		Frame.Current = {FGuid::NewGuid(), FGuid::NewGuid(), TEXT("Draw"), 1, 1};
		Frame.Previous = Frame.PreviousLocalMs = 160;
		Frame.Now = Frame.LocalMs = 180;
		TArray<FDreamSkillRoute> Routes;
		for (const auto& Window : Action.Windows)
		{
			auto& Route = Routes.AddDefaulted_GetRef();
			Route.From = Frame.State;
			Route.Edge.Id = Window.Id;
			Route.Edge.Trigger = TEXT("Input.Fire.Released");
			Route.Edge.Target = TEXT("Bow.Fire");
			Route.Edge.Window = Window.Id;
		}
		FDreamSkillInput Buffer;
		Buffer.Reset(140);
		Buffer.Push(TEXT("Input.Fire"), 0, Frame.Current);
		const uint64 Release = Buffer.Push(TEXT("Input.Fire.Released"), Frame.Now, Frame.Current);
		TestEqual(TEXT("No grace uses receipt"), Frame.Choose(Routes, Buffer).Index, 1);
		Buffer.SetAuthoritySample(Release, 149);
		TestEqual(TEXT("Sample in previous window does not claim later sibling"), Frame.Choose(Routes, Buffer).Index, 0);
		Buffer.SetAuthoritySample(Release, 150);
		TestEqual(TEXT("Exact boundary belongs to next interval"), Frame.Choose(Routes, Buffer).Index, 1);
		Buffer.SetAuthoritySample(Release, 149);
		Frame.bCompleted = true;
		TestEqual(TEXT("Never reopen completed action"), Frame.Choose(Routes, Buffer).Index, INDEX_NONE);
		Frame.bCompleted = false;
		Frame.bPending = true;
		TestEqual(TEXT("Never steal pending request"), Frame.Choose(Routes, Buffer).Index, INDEX_NONE);
		Frame.bPending = false;
		auto& Death = Routes.AddDefaulted_GetRef();
		Death.From = Frame.State;
		Death.Edge.Id = TEXT("Death");
		Death.Edge.Trigger = TEXT("Combat.Death");
		Death.Edge.Target = TEXT("Dead");
		Buffer.Push(TEXT("Combat.Death"), 180, Frame.Current);
		TestEqual(TEXT("Authority death remains final"), Frame.Choose(Routes, Buffer).Index, 2);
		return !HasAnyErrors();
	}
}
#endif
