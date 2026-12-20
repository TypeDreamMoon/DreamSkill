// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillTrackRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillComponent.h"
#include "DreamSkillMinimalBackend.h"
#include "DskTestWorld.h"
#include "DskHostTests.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Tests::TrackLife
{
	using Catalog = FDreamSkillTrackRegistry;

	struct FFixture
	{
		FDskTestWorld World;
		UDreamSkillComponent* Host = nullptr;
		UDreamSkillSet* Set = nullptr;
		TArray<FString> Trace;
		FGuid Handle;
		bool bSelfRemove = false, bRemovalDenied = false;
		FDreamSkillTrackSchema Schema;

		~FFixture()
		{
			if (Host) { Host->Unequip(); }
			Catalog::Unregister(Handle);
		}

		bool Setup(FAutomationTestBase& Test, bool Optional = false)
		{
			if (!World.Open(Test)) { return false; }
			Host = NewObject<UDreamSkillComponent>(World.Fighter);
			Host->RegisterComponent();
			Host->bAutoAdvance = false;
			Set = NewObject<UDreamSkillSet>();
			Set->SetId = TEXT("Life");
			auto* Skill = NewObject<UDreamSkillAsset>(Set);
			Set->Skills.Add(TEXT("Use"), Skill);
			Skill->Definition.SkillId = TEXT("Echo");
			Skill->Definition.Entry = TEXT("Show");
			auto& Action = Skill->Definition.Actions.AddDefaulted_GetRef();
			Action.Id = TEXT("Show");
			Action.DurationMs = 1000;
			Schema.Type = TEXT("LifecycleTest");
			Schema.bOptional = Optional;
			Schema.bPreview = true;
			for (int32 I : {1, 0})
			{
				auto& Clip = Action.Tracks.AddDefaulted_GetRef();
				Clip.Type = Schema.Type;
				Clip.Id = I == 0 ? TEXT("A") : TEXT("B");
				Clip.StartMs = 100 + I * 200;
				Clip.EndMs = Clip.StartMs + 200;
				Clip.bOptional = Optional;
			}
			return true;
		}

		FGuid Register()
		{
			FDreamSkillTrackCallbacks Calls;
			Calls.OnBegin = [this](const FDreamSkillTrackContext& C)
			{
				Trace.Add(FString::Printf(TEXT("+%s%d"), *C.Track.Id.ToString(), C.TimeMs));
				if (bSelfRemove) { bRemovalDenied = !Catalog::Unregister(Handle); }
			};
			Calls.OnSample = [this](const auto& C) { Trace.Add(FString::Printf(TEXT("=%s%d"), *C.Track.Id.ToString(), C.TimeMs)); };
			Calls.OnEnd = [this](const auto& C) { Trace.Add(FString::Printf(TEXT("-%s%d%s"), *C.Track.Id.ToString(), C.TimeMs, C.bCancelled ? TEXT("!") : TEXT(""))); };
			Calls.OnPreview = [](const FDreamSkillTrack&, int32 Ms) { return FString::FromInt(Ms); };
			FString Error;
			return Catalog::Register(Schema, MoveTemp(Calls), Error);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrackEvents, "DreamSkill.Track.Native.Intervals",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTrackEvents::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Setup(*this)) { return false; }
		FString Error;
		if (!TestTrue(TEXT("Equip"), F.Host->Equip(F.Set, NewObject<UDreamSkillMinimalBackend>(F.Host), Error))) { return false; }
		TestTrue(TEXT("Missing required provider denies action"), F.Host->Query(TEXT("Use")) == TEXT("MissingTrack")
			&& !F.Host->Request(TEXT("Use")).Committed());
		F.Handle = F.Register();
		if (!TestTrue(TEXT("Unique version"), F.Handle.IsValid() && !F.Register().IsValid())) { return false; }
		F.bSelfRemove = true;
		TestTrue(TEXT("Commit and jump across both clips"), F.Host->Request(TEXT("Use")).Committed()
			&& F.Host->AdvanceTo(F.Host->Current(), 550));
		TestTrue(TEXT("Unload during provider stack refused"), F.bRemovalDenied);
		TestEqual(TEXT("Sort boundaries independently of declaration order"), FString::Join(F.Trace, TEXT(",")),
			FString(TEXT("+A100,-A300,+B300,-B500")));
		TestTrue(TEXT("Finish once"), F.Host->Stop(F.Host->Current(), false) && F.Trace.Num() == 4);
		F.Trace.Reset();
		if (!TestTrue(TEXT("Start again"), F.Host->Request(TEXT("Use")).Committed())) { return false; }
		const auto First = F.Host->Current();
		TestTrue(TEXT("No duplicate samples"), F.Host->AdvanceTo(First, 180) && !F.Host->AdvanceTo(First, 180) && F.Trace.Num() == 2);
		const auto Old = F.Handle;
		TestTrue(TEXT("Removing a required provider ends the active cast"), Catalog::Unregister(Old) && !F.Host->IsActiveSkill() &&
			F.Host->IsRecovering() && FString::Join(F.Trace, TEXT(",")) == TEXT("+A100,=A180,-A180!"));
		F.Handle = F.Register();
		TestTrue(TEXT("New generation"), F.Handle.IsValid() && !Catalog::Unregister(Old) && !F.Host->AdvanceTo(First, 200));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptionalTrack, "DreamSkill.Track.Native.Optional",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FOptionalTrack::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Setup(*this, true)) { return false; }
		FString Error;
		if (!F.Host->Equip(F.Set, NewObject<UDreamSkillMinimalBackend>(F.Host), Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Run without optional extension"), F.Host->Request(TEXT("Use")).Committed());
		F.Handle = F.Register();
		TestTrue(TEXT("No late join"), F.Host->AdvanceTo(F.Host->Current(), 200) && F.Trace.IsEmpty());
		F.Host->Stop(F.Host->Current(), false);
		TestTrue(TEXT("Next generation has the provider"), F.Host->Request(TEXT("Use")).Committed()
			&& F.Host->AdvanceTo(F.Host->Current(), 200) && F.Trace.Num() == 2);
		TestTrue(TEXT("Unload only retires effects"), Catalog::Unregister(F.Handle) && F.Host->IsActiveSkill()
			&& F.Host->AdvanceTo(F.Host->Current(), 450) && F.Trace.Num() == 3 && F.Trace.Last() == TEXT("-A200!"));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPendingTrack, "DreamSkill.Track.Native.Pending",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FPendingTrack::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Setup(*this)) { return false; }
		F.Handle = F.Register();
		auto* Async = NewObject<UDskAsyncTestBackend>(F.Host);
		F.Set->Backend = Async->Kind();
		Async->bPending = true;
		FString Error;
		if (!F.Host->Equip(F.Set, Async, Error)) { AddError(Error); return false; }
		if (!TestTrue(TEXT("Deferred payment"), F.Host->Request(TEXT("Use")).Result == EDreamSkillResult::Pending)) { return false; }
		const auto Ticket = Async->Last;
		Catalog::Unregister(F.Handle);
		TestTrue(TEXT("Unload immediately aborts an outstanding ticket"), !F.Host->HasPending() && Async->Aborts.Contains(Ticket.RequestId));
		F.Handle = F.Register();
		Async->Resolve(Ticket, EDreamSkillResult::CommittedRunning);
		TestTrue(TEXT("Do not redirect a delayed payment to a newer registration"), F.Trace.IsEmpty() && !F.Host->IsActiveSkill()
			&& !F.Host->HasPending() && !Async->IsLive(Ticket.Handle));
		return !HasAnyErrors();
	}
}
#endif
