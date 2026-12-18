// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillClocks.h"
#include "DreamSkillExecution.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Clocks
{
	using EClock = EDreamSkillClock;
	using FEventPoint = FDreamSkillClockEvent;

	static FDreamSkillActionHandle Identity()
	{
		return {FGuid(1, 2, 3, 4), FGuid(11, 12, 13, 14), TEXT("Strike"), 1, 7};
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClockDomains, "DreamSkill.Core.Clocks.Domains",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FClockDomains::RunTest(const FString&)
	{
		FString Error;
		for (const auto Domain : {EClock::Combat, EClock::Action, EClock::Interaction, EClock::Input, EClock::Presentation, EClock::Replay})
		{
			FDreamSkillClocks Clock;
			const auto Start = Clock.Snapshot();
			TestTrue(TEXT("Independent 1.25x mapping"), Clock.Map(Domain, EClock::Root, 1250, Error)
				&& Clock.AdvanceTo(200000, Error) && Clock.TimeMs(Domain) == 250);
			const auto Jump = Clock.Snapshot();
			TestTrue(TEXT("Forward cue boundaries"), Jump.Crossed(Start, Domain, 1) && Jump.Crossed(Start, Domain, 250000)
				&& !Jump.Crossed(Start, Domain, 0) && !Jump.Crossed(Start, Domain, 250001));
			TestTrue(TEXT("Local pause survives a long frame"), Clock.Pause(Domain, true) && Clock.IsPaused(Domain)
				&& Clock.AdvanceTo(700000, Error) && Clock.TimeUs(Domain) == 250000 && Clock.TimeMs(EClock::Root) == 700
				&& !Clock.Snapshot().Crossed(Jump, Domain, 250000));
			TestTrue(TEXT("Change speed while paused, then resume without catch-up"),
				Clock.Map(Domain, EClock::Root, 500, Error) && Clock.Pause(Domain, false)
				&& Clock.AdvanceTo(1000000, Error) && Clock.TimeMs(Domain) == 400);
			FDreamSkillClockSample Earlier;
			TestTrue(TEXT("Reverse sampling respects historical speed and pause segments"),
				Clock.SampleAt(100000, Earlier, Error) && Earlier.TimeMs(Domain) == 125 && !Earlier.Crossed(Jump, Domain, 150000)
				&& Clock.SampleAt(650000, Earlier, Error) && Earlier.TimeMs(Domain) == 250
				&& Clock.SampleAt(850000, Earlier, Error) && Earlier.TimeMs(Domain) == 325 && Clock.TimeMs(Domain) == 400);
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClockMapping, "DreamSkill.Core.Clocks.Mapping",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FClockMapping::RunTest(const FString&)
	{
		FDreamSkillClocks C;
		FString Error;
		TestTrue(TEXT("A single combat slowdown propagates once"), C.Map(EClock::Combat, EClock::Root, 500, Error)
			&& C.Source(EClock::Action) == EClock::Combat && C.RatePermille(EClock::Action) == 1000
			&& C.AdvanceTo(120000, Error) && C.TimeMs(EClock::Action) == 60 && C.TimeMs(EClock::Input) == 120);
		TestTrue(TEXT("Session and visual tail continue through combat freeze"), C.Pause(EClock::Combat, true)
			&& C.AdvanceTo(320000, Error) && C.TimeMs(EClock::Action) == 60 && C.TimeMs(EClock::Interaction) == 320
			&& C.TimeMs(EClock::Presentation) == 320 && C.TimeMs(EClock::Input) == 320);
		TestTrue(TEXT("Switch a running action to session time without a jump"),
			C.Map(EClock::Action, EClock::Interaction, 1500, Error) && C.TimeMs(EClock::Action) == 60
			&& C.AdvanceTo(420000, Error) && C.TimeMs(EClock::Action) == 210);
		TestTrue(TEXT("Reject cycles including paused links"), C.Map(EClock::Interaction, EClock::Combat, 1000, Error)
			&& !C.Map(EClock::Combat, EClock::Action, 500, Error) && !Error.IsEmpty()
			&& C.Source(EClock::Combat) == EClock::Root && !C.Map(EClock::Input, EClock::Input, 1000, Error));
		C.Reset();
		if (!C.Map(EClock::Input, EClock::Root, 333, Error)) { AddError(Error); return false; }
		for (int32 I = 1; I <= 1000; ++I)
		{
			if (!C.AdvanceTo(I, Error) || !C.Pause(EClock::Replay, (I & 1) != 0)) { AddError(Error); return false; }
		}
		FDreamSkillClockSample Past;
		TestTrue(TEXT("No rate remainder lost across 1000 one-microsecond segments"), C.TimeUs(EClock::Input) == 333
			&& C.SampleAt(999, Past, Error) && Past.TimeUs(EClock::Input) == 332);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClockDeterminism, "DreamSkill.Core.Clocks.FrameSchedules",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FClockDeterminism::RunTest(const FString&)
	{
		const TArray<FEventPoint> Events = {
			{TEXT("ZInput"), 200000, EClock::Input}, {TEXT("Finish"), 400000}, {TEXT("Align"), 100000, EClock::Interaction},
			{TEXT("Begin"), 0}, {TEXT("AContact"), 100000}, {TEXT("Release"), 100001}, {TEXT("Next"), 400001},
			{TEXT("Align"), 100000, EClock::Interaction}, {TEXT("Combat"), 120000, EClock::Combat},
			{TEXT("DuringPause"), 300000, EClock::Input}, {TEXT("Ready"), 50000}
		};
		const TArray<FName> Expected = {TEXT("Begin"), TEXT("Align"), TEXT("Ready"), TEXT("AContact"), TEXT("ZInput"),
			TEXT("DuringPause"), TEXT("Release"), TEXT("Combat"), TEXT("Finish")};
		const auto Handle = Identity();
		for (int32 Fps : {30, 60, 120, 0})
		{
			FDreamSkillClocks Clock;
			FString Error;
			if (!Clock.BeginAuthority(Handle, Events, Error) || !Clock.Map(EClock::Combat, EClock::Root, 500, Error)
				|| !Clock.Map(EClock::Interaction, EClock::Root, 2000, Error)) { AddError(Error); return false; }
			TArray<int64> Times;
			if (!Fps) { Times = {200000, 400000, 1000000}; }
			else { for (int32 I = 0; I <= Fps; ++I) { Times.Add(int64(I) * 1000000 / Fps); } }
			TArray<FName> Observed;
			TArray<FEventPoint> Batch;
			for (const int64 Time : Times)
			{
				if (!Clock.AdvanceAuthority(Handle, Time, Batch, Error)) { AddError(Error); return false; }
				for (const auto& Event : Batch) { Observed.Add(Event.Id); }
				if (Time == 200000 || Time == 400000) { Clock.Pause(EClock::Combat, Time == 200000); }
			}
			TestTrue(FString::Printf(TEXT("Exact cross-domain sequence at %d fps (0 is a long frame)"), Fps), Observed == Expected);
			FDreamSkillClockSample Preview;
			TestTrue(TEXT("Rewind, resample and duplicate advance cannot commit twice"),
				Clock.SampleAt(50000, Preview, Error) && Preview.TimeMs(EClock::Action) == 25
				&& Clock.SampleAt(900000, Preview, Error) && Preview.TimeMs(EClock::Action) == 350
				&& !Clock.AdvanceAuthority(Handle, 200000, Batch, Error) && Batch.IsEmpty() && Clock.TimeMs(EClock::Action) == 400
				&& Clock.AdvanceAuthority(Handle, 1000000, Batch, Error) && Batch.IsEmpty()
				&& Clock.AdvanceAuthority(Handle, 1000002, Batch, Error) && Batch.Num() == 1 && Batch[0].Id == TEXT("Next"));
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClockAuthority, "DreamSkill.Core.Clocks.Authority",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FClockAuthority::RunTest(const FString&)
	{
		FDreamSkillClocks Clock;
		FString Error;
		const auto First = Identity();
		auto Second = First;
		++Second.Generation;
		TArray<FEventPoint> Batch;
		const TArray<FEventPoint> Points = {{TEXT("Enter"), 0}, {TEXT("Hit"), 15000}, {TEXT("Hit"), 15000}};
		TestTrue(TEXT("Entry is committed once"), Clock.BeginAuthority(First, Points, Error)
			&& Clock.AdvanceAuthority(First, 0, Batch, Error) && Batch.Num() == 1 && Batch[0].Id == TEXT("Enter")
			&& !Clock.BeginAuthority(First, Points, Error) && Clock.AdvanceAuthority(First, 0, Batch, Error) && Batch.IsEmpty());
		TestTrue(TEXT("No presentation or replay dependency for gameplay"),
			!Clock.Map(EClock::Combat, EClock::Presentation, 1000, Error) && !Clock.Map(EClock::Input, EClock::Replay, 500, Error));
		for (const auto& Bad : TArray<FEventPoint>{{NAME_None, 0}, {TEXT("Hit"), -1}, {TEXT("Hit"), 1, EClock::Replay},
			{TEXT("Hit"), 1, EClock::Presentation}, {TEXT("Hit"), 1, EClock::Root}, {TEXT("Hit"), 5}})
		{
			auto Invalid = Points;
			Invalid.Add(Bad);
			TestTrue(TEXT("Invalid schedules cannot replace the live ledger"), !Clock.BeginAuthority(Second, Invalid, Error) && !Error.IsEmpty());
		}
		for (int32 I = 0; I < 5; ++I)
		{
			auto Wrong = First;
			if (I == 0) { Wrong.Owner = FGuid::NewGuid(); }
			if (I == 1) { Wrong.ExecutionId = FGuid::NewGuid(); }
			if (I == 2) { Wrong.ActionId = TEXT("Other"); }
			if (I == 3) { ++Wrong.Version; }
			if (I == 4) { ++Wrong.Generation; }
			TestTrue(TEXT("All handle fields are checked"), !Clock.AdvanceAuthority(Wrong, 20000, Batch, Error) && Batch.IsEmpty());
		}
		TestTrue(TEXT("Original generation remains usable"), !Clock.AdvanceTo(15000, Error)
			&& !Clock.AdvanceActionMs(First, 15, Batch, Error) && Clock.AdvanceAuthority(First, 15000, Batch, Error)
			&& Batch.Num() == 1 && Batch[0].Id == TEXT("Hit"));
		TestTrue(TEXT("External action time is already scaled"), Clock.BeginAuthority(Second, Points, Error, EDreamSkillClockDriver::ExternalAction)
			&& !Clock.BeginAuthority(First, Points, Error) && !Clock.AdvanceAuthority(Second, 15000, Batch, Error)
			&& !Clock.AdvanceActionMs(First, 15, Batch, Error) && !Clock.Pause(EClock::Action, true)
			&& !Clock.Map(EClock::Action, EClock::Combat, 500, Error) && Clock.Map(EClock::Combat, EClock::Root, 500, Error)
			&& Clock.AdvanceActionMs(Second, 15, Batch, Error) && Batch.Num() == 2 && Clock.TimeMs(EClock::Action) == 15
			&& Clock.TimeUs(EClock::Combat) == 7500);
		Clock.Reset();
		TestTrue(TEXT("Finished execution rejects late callbacks"), !Clock.AdvanceActionMs(Second, 17, Batch, Error) && Batch.IsEmpty());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClockRange, "DreamSkill.Core.Clocks.InvalidAndOverflow",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FClockRange::RunTest(const FString&)
	{
		FDreamSkillClocks Clock;
		FString Error;
		const auto Bad = static_cast<EClock>(255);
		TestTrue(TEXT("Bad domains, root writes and invalid rates rejected"), !Clock.Pause(Bad, true) && !Clock.Pause(EClock::Root, true)
			&& !Clock.Map(EClock::Root, EClock::Action, 500, Error) && !Clock.Map(Bad, EClock::Root, 500, Error)
			&& !Clock.Map(EClock::Input, Bad, 500, Error) && !Clock.Map(EClock::Input, EClock::Root, 0, Error)
			&& !Clock.Map(EClock::Input, EClock::Root, -1, Error) && Clock.TimeMs(Bad) == INDEX_NONE);
		TestTrue(TEXT("Negative and decreasing root times rejected"), !Clock.AdvanceTo(-1, Error) && Clock.AdvanceTo(123, Error)
			&& !Clock.AdvanceTo(122, Error) && Clock.TimeUs(EClock::Root) == 123);
		auto Saved = Clock.Snapshot();
		TestTrue(TEXT("Atomic overflow rejection"), Clock.Map(EClock::Action, EClock::Root, 2000, Error)
			&& !Clock.AdvanceTo(MAX_int64, Error) && !Clock.SampleAt(MAX_int64, Saved, Error)
			&& Saved.TimeUs(EClock::Root) == 123 && Clock.TimeUs(EClock::Root) == 123 && Clock.TimeUs(EClock::Action) == 123);
		TestTrue(TEXT("Exact 1x is safe over the full range"), Clock.Map(EClock::Action, EClock::Root, 1000, Error)
			&& Clock.AdvanceTo(MAX_int64, Error) && Clock.TimeUs(EClock::Action) == MAX_int64);
		return !HasAnyErrors();
	}
}
#endif
