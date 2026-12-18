// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSampling.h"
#include "Misc/AutomationTest.h"
#include <limits>

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Sampling
{
	struct FFixture
	{
		FDreamSkillDefinition Skill;
		FDreamSkillAction Action;
		TArray<FDreamSkillHitSample> Schedule;
		FString Error;

		FFixture()
		{
			Action.Id = TEXT("Slam");
			Action.DurationMs = 1500;
			auto& Hit = Skill.Hits.AddDefaulted_GetRef();
			Hit.Id = TEXT("Quake");
			Hit.Origin = TEXT("Self");
			Hit.RadiusCm = 950.f;
			Hit.RepeatIntervalMs = 250;
		}

		FDreamSkillHitEvent& Add(int32 Start, int32 End = INDEX_NONE, int32 Every = 0)
		{
			auto& Event = Action.HitEvents.AddDefaulted_GetRef();
			Event.Hit = Skill.Hits[0].Id;
			Event.StartMs = Start;
			Event.EndMs = End;
			Event.EveryMs = Every;
			return Event;
		}

		bool Build() { return FDreamSkillSampling::Build(Skill, Action, Schedule, Error); }
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskSamplingCadence, "DreamSkill.Combat.Sampling.Cadence",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskSamplingCadence::RunTest(const FString& Parameters)
	{
		FFixture F;
		auto& Event = F.Add(400, 1150, 250);
		auto& Hit = F.Skill.Hits[0];
		auto Replay = [&](int32 Fps)
		{
			FDreamSkillSampling Ledger;
			TArray<double> Contacts;
			int32 Cursor = 0;
			// Fps == 0 feeds the entire action in one step, including the end of the hit range.
			const int32 Frames = Fps ? F.Action.DurationMs * Fps / 1000 : 1;
			for (int32 Frame = 1; Frame <= Frames; ++Frame)
			{
				const double Now = double(F.Action.DurationMs) * Frame / Frames;
				while (Cursor < F.Schedule.Num() && F.Schedule[Cursor].AtMs <= Now)
				{
					const auto& Sample = F.Schedule[Cursor++];
					if (Ledger.Eligible(Sample.EventIndex, 42, Sample.AtMs, Hit.RepeatIntervalMs))
					{
						Ledger.Confirm(Sample.EventIndex, 42, Sample.AtMs);
						Contacts.Add(Sample.AtMs);
					}
				}
			}
			return Contacts;
		};

		for (const int32 Every : {250, 125, 0})
		{
			Event.EveryMs = Every;
			Hit.Samples = Every ? 1 : 6;
			if (!F.Build()) { AddError(F.Error); return false; }
			TestEqual(TEXT("Spatial checks come from Every or Samples"), F.Schedule.Num(), Every == 250 ? 3 : 6);
			for (const int32 Fps : {30, 60, 120, 0})
			{
				TestTrue(FString::Printf(TEXT("Quake every=%d fps=%d confirms exactly three hits"), Every, Fps),
					Replay(Fps) == TArray<double>{400., 650., 900.});
			}
		}
		Hit.RepeatIntervalMs = 0;
		if (!F.Build()) { AddError(F.Error); return false; }
		TestTrue(TEXT("Once per target keeps all six spatial queries"), F.Schedule.Num() == 6 && Replay(0) == TArray<double>{400.});
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskSamplingBoundaries, "DreamSkill.Combat.Sampling.Boundaries",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskSamplingBoundaries::RunTest(const FString& Parameters)
	{
		FFixture F;
		auto& Hit = F.Skill.Hits[0];
		Hit.Shape = EDreamSkillHitShape::SocketSweep;
		Hit.From = TEXT("Base");
		Hit.To = TEXT("Tip");
		Hit.Samples = 3;
		F.Add(101);
		F.Add(100, 101);
		F.Add(101, 112, 7);
		F.Add(F.Action.DurationMs);
		if (!F.Build()) { AddError(F.Error); return false; }
		const auto& S = F.Schedule;
		if (!TestEqual(TEXT("Two point hits plus two sweeps with tails"), S.Num(), 9)) { return false; }
		TestTrue(TEXT("Sub-millisecond samples stay distinct"), S[0].AtMs == 100.
			&& S[1].AtMs == 301. / 3. && S[2].AtMs == 302. / 3.);
		TestTrue(TEXT("Close previous sweep before adjacent point and range, then preserve author order"),
			S[3].AtMs == 101. && S[3].bClosing && S[3].EventIndex == 1
			&& S[4].AtMs == 101. && !S[4].bClosing && S[4].EventIndex == 0
			&& S[5].AtMs == 101. && !S[5].bClosing && S[5].EventIndex == 2);
		TestTrue(TEXT("Uneven final sweep and point at action duration"), S[6].AtMs == 108. && !S[6].bClosing
			&& S[7].AtMs == 112. && S[7].bClosing && S[8].AtMs == 1500. && !S[8].bClosing);

		F.Action.HitEvents.Reset();
		F.Action.DurationMs = MAX_int32;
		F.Add(MAX_int32 - 1, MAX_int32);
		if (!F.Build()) { AddError(F.Error); return false; }
		TestTrue(TEXT("Late fractional samples survive large action offsets"), S.Num() == 4
			&& S[0].AtMs < S[1].AtMs && S[1].AtMs < S[2].AtMs && S[2].AtMs < S[3].AtMs && S[3].AtMs == MAX_int32);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskSamplingLedger, "DreamSkill.Combat.Sampling.Ledger",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskSamplingLedger::RunTest(const FString& Parameters)
	{
		FDreamSkillSampling Ledger;
		TestTrue(TEXT("Query without confirmation does not consume a target"),
			Ledger.Eligible(0, 1, 0., 0) && Ledger.Eligible(0, 1, 0., 0));
		Ledger.Confirm(0, 1, 0.);
		TestTrue(TEXT("Deduplicate at zero and throughout the same event"),
			!Ledger.Eligible(0, 1, 0., 0) && !Ledger.Eligible(0, 1, 500., 0));
		TestTrue(TEXT("Separate 64-bit targets, hit events and action instances"),
			Ledger.Eligible(0, 0x100000001ULL, 0., 0) && Ledger.Eligible(1, 1, 0., 0)
			&& FDreamSkillSampling().Eligible(0, 1, 0., 0));
		Ledger.Confirm(1, 1, 5. / 6.);
		Ledger.Confirm(1, 1, 0.);
		TestTrue(TEXT("Exact fractional interval accepted, early contact and stale confirmation ignored"),
			!Ledger.Eligible(1, 1, 11. / 6. - 1.e-10, 1) && Ledger.Eligible(1, 1, 11. / 6., 1));
		const double Invalid = std::numeric_limits<double>::quiet_NaN();
		Ledger.Confirm(1, 2, Invalid);
		TestTrue(TEXT("Invalid contacts cannot consume eligibility"), !Ledger.Eligible(1, 2, Invalid, 0)
			&& !Ledger.Eligible(1, 0, 1., 0) && !Ledger.Eligible(1, 2, 1., -1) && Ledger.Eligible(1, 2, 1., 0));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskSamplingInvalid, "DreamSkill.Combat.Sampling.Invalid",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskSamplingInvalid::RunTest(const FString& Parameters)
	{
		FFixture F;
		F.Add(400);
		if (!F.Build()) { AddError(F.Error); return false; }
		auto Reject = [&](const TCHAR* Label)
		{
			TestTrue(Label, !F.Build() && !F.Error.IsEmpty() && F.Schedule.Num() == 1 && F.Schedule[0].AtMs == 400.);
		};
		auto& Event = F.Add(0, INDEX_NONE, 1);
		Reject(TEXT("Point cannot have cadence"));
		Event.EndMs = 0;
		Reject(TEXT("Empty range"));
		Event.EndMs = F.Action.DurationMs = MAX_int32;
		Reject(TEXT("Oversized cadence expansion"));
		Event.EveryMs = 0;
		F.Skill.Hits[0].Samples = MAX_int32;
		Reject(TEXT("Oversized count expansion"));
		F.Skill.Hits[0].Samples = 1;
		Event.Hit = TEXT("Unknown");
		Reject(TEXT("Unresolved reference"));
		F.Action.HitEvents.Reset();
		TestTrue(TEXT("Empty action replaces old plan and clears error"), F.Build() && F.Schedule.IsEmpty() && F.Error.IsEmpty());
		return !HasAnyErrors();
	}
}
#endif
