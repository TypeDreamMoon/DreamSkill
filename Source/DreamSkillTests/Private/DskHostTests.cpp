// Copyright DreamMoon. All Rights Reserved.

#include "DskHostTests.h"

#include "DreamSkillComponent.h"
#include "DskGasFixture.h"
#include "Misc/AutomationTest.h"

bool UDskAsyncTestBackend::Equip(AActor* Owner, const UDreamSkillSet& Set, FString& Error)
{
	bEquipped = Owner != nullptr && Set.Backend == Kind();
	return bEquipped;
}

void UDskAsyncTestBackend::Reset()
{
	bEquipped = false;
	Live.Reset();
}

void UDskAsyncTestBackend::Commit(const FDreamSkillRequest& Ticket)
{
	if (Ticket.bInternal)
	{
		Live.RemoveAll([&](const FDreamSkillActionHandle& H)
		{
			return H.ExecutionId == Ticket.Handle.ExecutionId && H.Generation < Ticket.Handle.Generation;
		});
	}
	Live.AddUnique(Ticket.Handle);
}

FDreamSkillReply UDskAsyncTestBackend::Request(const FDreamSkillRequest& In)
{
	++RequestCount;
	Last = In;
	if (bPending) return {EDreamSkillResult::Pending, NAME_None};
	Commit(In);
	return {EDreamSkillResult::CommittedRunning, NAME_None};
}

void UDskAsyncTestBackend::Stop(const FDreamSkillActionHandle& Handle, bool bCancelled)
{
	Stops.Add(Handle);
	Live.Remove(Handle);
}

void UDskAsyncTestBackend::Resolve(FDreamSkillRequest Ticket, EDreamSkillResult Result)
{
	// A real completion may race Abort. The host must retire any orphaned committed handle.
	if (Result == EDreamSkillResult::CommittedRunning) Commit(Ticket);
	OnResolved.ExecuteIfBound(Ticket.RequestId, Ticket.Handle, FDreamSkillReply{Result, NAME_None});
}

void UDskAsyncTestBackend::EndExternally(FDreamSkillActionHandle Handle, bool bCancelled)
{
	Live.Remove(Handle);
	OnEnded.ExecuteIfBound(Handle, bCancelled);
}

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Host
{
	using EResult = EDreamSkillResult;

	struct FFixture
	{
		FDskGasFixture World;
		UDreamSkillComponent* Host = nullptr;
		UDskAsyncTestBackend* Backend = nullptr;
		UDreamSkillSet* Set = nullptr;
		TArray<FDreamSkillActionHandle> Starts, Finishes;

		~FFixture()
		{
			if (!Host) return;
			Host->OnStarted.Clear();
			Host->OnFinished.Clear();
			Host->Unequip();
		}

		bool Open(FAutomationTestBase& Test)
		{
			if (!World.Open(Test)) return false;
			Host = NewObject<UDreamSkillComponent>(World.Fighter);
			Host->RegisterComponent();
			Backend = NewObject<UDskAsyncTestBackend>(Host);
			Set = NewObject<UDreamSkillSet>();
			Set->SetId = TEXT("TestSet");
			Set->Backend = Backend->Kind();
			for (FName Slot : {FName(TEXT("Sword")), FName(TEXT("Frost"))})
			{
				UDreamSkillAsset* Skill = NewObject<UDreamSkillAsset>(Set);
				Skill->Definition.SkillId = Slot;
				Skill->Definition.Ability = TEXT("TestAbility");
				Skill->Definition.Entry = TEXT("First");
				for (FName Name : {FName(TEXT("First")), FName(TEXT("Second"))})
				{
					FDreamSkillAction& Action = Skill->Definition.Actions.AddDefaulted_GetRef();
					Action.Id = Name;
					Action.DurationMs = 900;
				}
				Set->Skills.Add(Slot, Skill);
			}
			FString Error;
			if (!Host->Equip(Set, Backend, Error))
			{
				Test.AddError(TEXT("Cannot equip async test backend: ") + Error);
				return false;
			}
			Host->OnStarted.AddLambda([this](FDreamSkillActionHandle Handle) { Starts.Add(Handle); });
			Host->OnFinished.AddLambda([this](FDreamSkillActionHandle Handle) { Finishes.Add(Handle); });
			return true;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskHostPending, "DreamSkill.Runtime.Host.Pending",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskHostPending::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) return false;
		F.Backend->Denial = TEXT("OutOfRange");
		TestTrue(TEXT("Query and failed request have no commit side effects"),
			F.Host->Query(TEXT("Sword")) == F.Backend->Denial && F.Host->Request(TEXT("Sword")).Result == EResult::RejectedStopped
			&& !F.Host->IsRecovering() && F.Backend->RequestCount == 0 && F.Starts.IsEmpty());

		F.Backend->Denial = NAME_None;
		if (!TestTrue(TEXT("Start Sword"), F.Host->Request(TEXT("Sword")).Result == EResult::CommittedRunning)) return false;
		const FDreamSkillActionHandle Sword = F.Host->Current();
		F.Backend->bPending = true;
		if (!TestTrue(TEXT("Frost awaits commit"), F.Host->Request(TEXT("Frost")).Result == EResult::Pending)) return false;
		const FDreamSkillRequest First = F.Backend->Last;
		TestTrue(TEXT("The pending branch has its own ticket and no ownership yet"), First.RequestId.IsValid() && First.Action()
			&& First.Handle.ExecutionId != Sword.ExecutionId && F.Host->Current() == Sword && F.Host->HasPending()
			&& F.Host->ActiveSlot() == TEXT("Sword") && F.Backend->IsLive(Sword) && F.Starts.Num() == 1 && F.Finishes.IsEmpty());
		F.Host->Request(TEXT("Frost"));
		TestTrue(TEXT("Do not issue a second request while pending"), F.Backend->RequestCount == 2 && F.Backend->Last.RequestId == First.RequestId);
		F.Backend->Resolve(First, EResult::RejectedAlive);
		TestTrue(TEXT("Rejection keeps the exact foreground generation"), !F.Host->HasPending() && F.Host->Current() == Sword
			&& !F.Host->IsRecovering() && F.Finishes.IsEmpty() && F.Backend->Stops.IsEmpty());

		if (!TestTrue(TEXT("New pending branch"), F.Host->Request(TEXT("Frost")).Result == EResult::Pending)) return false;
		const FDreamSkillRequest Second = F.Backend->Last;
		TestTrue(TEXT("Retry has a new ID"), Second.RequestId != First.RequestId);
		F.Backend->Resolve(First, EResult::RejectedStopped);
		TestTrue(TEXT("Old rejection cannot invalidate retry"), F.Host->HasPending() && F.Host->Current() == Sword);
		F.Backend->Resolve(Second, EResult::CommittedRunning);
		TestTrue(TEXT("Only the committed branch takes over"), !F.Host->HasPending() && F.Host->Current() == Second.Handle
			&& F.Host->ActiveSlot() == TEXT("Frost") && F.Backend->Stops.Contains(Sword) && !F.Backend->IsLive(Sword)
			&& F.Finishes.Num() == 1 && F.Finishes[0] == Sword && F.Starts.Num() == 2 && F.Starts.Last() == Second.Handle);
		const int32 Stops = F.Backend->Stops.Num();
		F.Backend->Resolve(Second, EResult::CommittedRunning);
		F.Backend->EndExternally(Sword, true);
		TestTrue(TEXT("Duplicate success and old end cannot stop the winner"), F.Host->Current() == Second.Handle
			&& F.Backend->IsLive(Second.Handle) && F.Backend->Stops.Num() == Stops && F.Starts.Num() == 2 && F.Finishes.Num() == 1);
		return !HasAnyErrors();
	}
}
#endif
