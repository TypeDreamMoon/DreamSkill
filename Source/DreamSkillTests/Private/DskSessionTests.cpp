// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillComponent.h"
#include "DskHostTests.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Session
{
	using ETiming = EDreamSkillRoleTiming;
	using EClock = EDreamSkillClock;
	using EResult = EDreamSkillResult;

	struct FFixture
	{
		AActor* Target = NewObject<AActor>();
		AActor* Hero = NewObject<AActor>();
		UDreamSkillComponent* Host = NewObject<UDreamSkillComponent>(Hero);
		UDskAsyncTestBackend* Backend = NewObject<UDskAsyncTestBackend>(Host);
		TSharedPtr<FDreamSkillLeaseTable> Table = MakeShared<FDreamSkillLeaseTable>();
		int32 Samples = 0, Hits = 0, Releases = 0;
		~FFixture() { Host->Unequip(); }

		bool Open(FAutomationTestBase& Test)
		{
			auto* Set = NewObject<UDreamSkillSet>();
			Set->Backend = Backend->Kind();
			Set->SetId = TEXT("Pair");
			auto* Asset = NewObject<UDreamSkillAsset>(Set);
			Set->Skills.Add(TEXT("Use"), Asset);
			auto& Def = Asset->Definition;
			Def.SkillId = TEXT("Use");
			Def.Entry = TEXT("Hold");
			for (FName Name : {FName(TEXT("Hold")), FName(TEXT("Finish"))})
			{
				auto& Action = Def.Actions.AddDefaulted_GetRef();
				Action.Id = Name;
				Action.DurationMs = 600;
				Action.Markers.Add(TEXT("Release"), 100);
				Action.Markers.Add(TEXT("Impact"), 200);
			}
			auto Role = [&](FName Name, ETiming Timing)
			{
				FDreamSkillRoleDeclaration R;
				R.Name = R.Source = Name;
				R.bExplicit = true;
				R.Timing = Timing;
				if (Timing == ETiming::Cast) { R.Access = EDreamSkillRoleAccess::Write; }
				Set->RoleDeclarations.Add(Name, R);
			};
			Role(TEXT("Partner"), ETiming::Cast);
			Role(TEXT("Aim"), ETiming::Release);
			Role(TEXT("Enemy"), ETiming::Hit);
			Role(TEXT("Focus"), ETiming::Continuous);
			FString Error;
			if (!Host->Equip(Set, Backend, Error)) { Test.AddError(Error); return false; }
			return Host->BindRoles([this](const FDreamSkillActionHandle&, const FDreamSkillRoleDeclaration& R,
				TArray<FDreamSkillRoleValue>& Values, FString&)
			{
				if (R.Timing == ETiming::Hit) { ++Hits; }
				if (R.Timing == ETiming::Release) { ++Releases; }
				if (R.Timing == ETiming::Continuous) { ++Samples; }
				auto& V = Values.AddDefaulted_GetRef();
				V.Id = 7;
				V.Object = Target;
				return true;
			}, Table);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeferredOwnership, "DreamSkill.Runtime.Session.DeferredOwnership",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDeferredOwnership::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		F.Backend->bPending = true;
		auto& Host = *F.Host;
		const FName Use(TEXT("Use"));
		TestTrue(TEXT("Reserve only on submit"), Host.Query(Use).IsNone() && !F.Table->Num() &&
			Host.Request(Use).Result == EResult::Pending && F.Table->Num() == 1);
		auto Expired = F.Backend->Last;
		Host.AdvancePending(Host.TimeoutMs);
		TArray<FDreamSkillRoleValue> Values;
		TestTrue(TEXT("Timeout releases candidates and invalidates retained tickets"),
			!F.Table->Num() && !Expired.ReadRole(TEXT("Partner"), Values) && F.Backend->Aborts.Contains(Expired.RequestId));
		Host.Request(Use);
		const auto Accepted = F.Backend->Last;
		F.Backend->Resolve(Expired, EResult::CommittedRunning);
		F.Backend->Resolve(Accepted, EResult::CommittedRunning);
		const auto First = Host.Current();
		FDreamSkillLeaseInfo Prior, Next;
		if (!TestTrue(TEXT("Late success cannot steal current lease"), First == Accepted.Handle &&
			!F.Backend->IsLive(Expired.Handle) && F.Table->Find(F.Target, TEXT("Control"), Prior))) { return false; }
		TestTrue(TEXT("Keep old writer until backend approval"),
			Host.EnterAction(First, TEXT("Finish")).Result == EResult::Pending && F.Table->IsCurrent(Prior.Handle));
		F.Backend->Resolve(F.Backend->Last, EResult::RejectedAlive);
		TestTrue(TEXT("Rejected transition leaves old writer intact"), Host.Current() == First && F.Table->IsCurrent(Prior.Handle));
		Host.EnterAction(First, TEXT("Finish"));
		F.Backend->Resolve(F.Backend->Last, EResult::CommittedRunning);
		TestTrue(TEXT("Only new generation can release"), Host.Current().Generation == 2 && !F.Table->Release(Prior.Handle) &&
			F.Table->Find(F.Target, TEXT("Control"), Next) && Next.Handle.Action == Host.Current() &&
			!Accepted.ReadRole(TEXT("Partner"), Values) && !Host.Stop(First));
		F.Target->MarkAsGarbage();
		TestTrue(TEXT("Loss ends the running execution"), !Host.AdvanceTo(Host.Current(), 250) &&
			!Host.IsActiveSkill() && Host.IsRecovering() && !F.Table->Num() && F.Backend->Live.IsEmpty());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProviderTeardown, "DreamSkill.Runtime.Session.PreviewTeardown",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FProviderTeardown::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		bool bNestedBlocked = false;
		F.Host->BindRoles([&](const FDreamSkillActionHandle&, const FDreamSkillRoleDeclaration&, TArray<FDreamSkillRoleValue>& Out, FString&)
		{
			bNestedBlocked = F.Host->Request(TEXT("Use")).Reason == TEXT("Busy");
			F.Host->Unequip();
			auto& V = Out.AddDefaulted_GetRef();
			V.Id = 1;
			V.Object = F.Target;
			return true;
		}, F.Table);
		TestTrue(TEXT("Provider teardown never queries a released backend"), F.Host->Query(TEXT("Use")) == TEXT("Unequipped")
			&& bNestedBlocked && !F.Backend->bEquipped && !F.Table->Num() && !F.Backend->RequestCount);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSignals, "DreamSkill.Runtime.Session.MarkersAndReplay",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSignals::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Open(*this) || !TestTrue(TEXT("Start"), F.Host->Request(TEXT("Use")).Committed())) { return false; }
		auto& Host = *F.Host;
		const auto H = Host.Current();
		FString Error;
		TestTrue(TEXT("External action remains authoritative"), Host.PauseClock(H, EClock::Input, true) &&
			!Host.PauseClock(H, EClock::Action, true) && Host.MapClock(H, EClock::Interaction, EClock::Action, 500, Error));
		TestTrue(TEXT("Entry then one step crosses both markers"), Host.AdvanceTo(H, 250) && F.Samples == 2 && F.Hits == 1 && F.Releases == 1);
		auto Snap = Host.SessionSnapshot();
		TestTrue(TEXT("Live readout reflects actual source, writer and timeline"), Snap.Owners.FindRef(TEXT("Partner")) == F.Hero->GetName() &&
			Snap.Sources.FindRef(TEXT("Partner")) == F.Target->GetName() && Snap.TimesMs.Num() == 6 &&
			Snap.TimesMs.FindRef(TEXT("Input")) == 0 && Snap.TimesMs.FindRef(TEXT("Interaction")) == 125);
		FDreamSkillClockSample Sample;
		TestTrue(TEXT("Scrubbing cannot execute gameplay"), Host.SampleClocks(H, 50000, Sample, Error) &&
			Sample.TimeMs(EClock::Interaction) == 25 && F.Hits == 1 && F.Releases == 1 && F.Samples == 2);
		const auto HitId = FGuid::NewGuid();
		TestTrue(TEXT("One physical occurrence may only resolve once"), Host.ResolveRoles(H, ETiming::Hit, HitId) &&
			!Host.ResolveRoles(H, ETiming::Hit, HitId) && Host.ResolveRoles(H, ETiming::Release, FGuid::NewGuid()) &&
			F.Hits == 2 && F.Releases == 1);
		TestTrue(TEXT("Old callbacks become inert"), Host.Stop(H, false) && !Host.ResolveRoles(H, ETiming::Hit, FGuid::NewGuid()) &&
			Host.SessionSnapshot().TimesMs.IsEmpty() && F.Hits == 2 && !F.Table->Num());
		return !HasAnyErrors();
	}
}
#endif
