// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillNetHistory.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillArbitration.h"
#include "Misc/AutomationTest.h"

namespace UE::DreamSkill::Tests::NetHistory
{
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
