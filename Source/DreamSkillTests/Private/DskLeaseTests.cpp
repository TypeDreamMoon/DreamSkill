// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillLeases.h"
#include "Components/SceneComponent.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Leases
{
	static FDreamSkillActionHandle Action()
	{
		return {FGuid::NewGuid(), FGuid::NewGuid(), TEXT("Interact"), 1, 1};
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLeaseContention, "DreamSkill.Core.Leases.Contention",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FLeaseContention::RunTest(const FString&)
	{
		auto* A = NewObject<USceneComponent>();
		auto* B = NewObject<USceneComponent>();
		auto* Door = NewObject<USceneComponent>();
		auto* Other = NewObject<USceneComponent>();
		const auto First = Action(), Second = Action();
		FDreamSkillLeaseHandle Winner, Loser;
		FDreamSkillLeaseInfo Info;
		FString Error, Restored;
		FDreamSkillLeaseTable Table;
		const FDreamSkillLeaseRequest Control[] = {
			{Door, TEXT("Motion.Z"), TEXT("Door"), [&](UObject&) { Restored += TEXT("Z"); }},
			{Door, TEXT("Motion.X"), TEXT("Door"), [&](UObject&) { Restored += TEXT("X"); }}
		};
		if (!TestTrue(TEXT("First interaction reserves two axes"), Table.Acquire(A, First, Control, Winner, Error))) { return false; }

		TArray<FDreamSkillLeaseRequest> Attempt{
			{Door, TEXT("Motion.Z"), TEXT("Alias"), {}},
			{Door, TEXT("Motion.X"), TEXT("Receiver"), {}},
			{Door, TEXT("Camera"), TEXT("Viewer"), [&](UObject&) { Restored += TEXT("!"); }}
		};
		for (int32 Order = 0; Order < 2; ++Order)
		{
			TestFalse(TEXT("Second writer loses"), Table.Acquire(B, Second, Attempt, Loser, Error, &Info));
			TestTrue(TEXT("Stable conflict identifies actual holder"), Info.Handle == Winner && Info.Owner.Get() == A
				&& Info.Target.Get() == Door && Info.Role == TEXT("Door") && Info.Channel == TEXT("Motion.X")
				&& Error.Contains(TEXT("Receiver")) && Error.Contains(TEXT("Motion.X")));
			TestTrue(TEXT("No partial camera lease or cleanup"), !Table.Find(Door, TEXT("Camera"), Info)
				&& !Loser.Id.IsValid() && Restored.IsEmpty() && Table.Num() == 2);
			Attempt.Swap(0, 2);
		}
		const FDreamSkillLeaseRequest Duplicate[] = {
			{Door, TEXT("Motion.Y"), TEXT("Door"), {}}, {Door, TEXT("motion.y"), TEXT("Alias"), {}}
		};
		TestTrue(TEXT("Duplicate aliases rejected before publishing"), !Table.Acquire(A, First, Duplicate, Loser, Error)
			&& Error.Contains(TEXT("duplicate")) && Table.Num() == 2);
		const FDreamSkillLeaseRequest Separate[] = {
			{Door, TEXT("Motion.Y"), TEXT("Door"), {}}, {Other, TEXT("Motion.X"), TEXT("Door"), {}}
		};
		TestTrue(TEXT("Independent object and channel"), Table.Acquire(B, Second, Separate, Loser, Error)
			&& Table.Num() == 4 && Table.Find(Other, TEXT("Motion.X"), Info) && Info.Handle == Loser);
		TestTrue(TEXT("Release only winner in reverse sorted order"), Table.Release(Winner) && Restored == TEXT("ZX")
			&& Table.Num() == 2 && Table.IsCurrent(Loser));
		Table.Reset();
		TestTrue(TEXT("No duplicate restore"), !Table.Release(Winner) && !Table.Release(Loser) && Restored == TEXT("ZX") && !Table.Num());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLeaseGeneration, "DreamSkill.Core.Leases.Generation",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FLeaseGeneration::RunTest(const FString&)
	{
		auto* Owner = NewObject<USceneComponent>();
		auto* Target = NewObject<USceneComponent>();
		auto Current = Action();
		FDreamSkillLeaseHandle Old, Replacement, New;
		FString Error;
		int32 Restored = 0;
		FDreamSkillLeaseTable Table;
		const FDreamSkillLeaseRequest Requests[] = {
			{Target, TEXT("Control"), TEXT("Receiver"), [&](UObject& Object) { if (&Object == Target) { ++Restored; } }}
		};
		TestFalse(TEXT("Require action identity"), Table.Acquire(Owner, {}, Requests, Old, Error));
		TestFalse(TEXT("Require resources"), Table.Acquire(Owner, Current, {}, Old, Error));
		if (!TestTrue(TEXT("Reserve and release"), Table.Acquire(Owner, Current, Requests, Old, Error) && Table.Release(Old))) { return false; }
		TestTrue(TEXT("Same-generation reacquisition has its own ID"), Table.Acquire(Owner, Current, Requests, Replacement, Error)
			&& Old.Id != Replacement.Id && !Table.Release(Old) && Table.IsCurrent(Replacement));
		TestTrue(TEXT("Release replacement"), Table.Release(Replacement));
		++Current.Generation;
		if (!TestTrue(TEXT("Re-enter action"), Table.Acquire(Owner, Current, Requests, New, Error))) { return false; }
		auto Stale = New;
		Stale.Action = Old.Action;
		TestTrue(TEXT("Old generation cannot affect new writer"), !Table.IsCurrent(Stale) && !Table.Release(Stale)
			&& !Table.Release(Old) && Restored == 2 && Table.IsCurrent(New));
		FDreamSkillLeaseTable Independent;
		TestTrue(TEXT("No static registry shared across scenes"), Independent.Acquire(Owner, Current, Requests, Replacement, Error)
			&& !Table.Release(Replacement) && !Independent.Release(New));
		Independent.Reset();
		Table.Reset();
		TestEqual(TEXT("One restore per successful batch"), Restored, 4);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLeaseCleanup, "DreamSkill.Core.Leases.LossAndReentry",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FLeaseCleanup::RunTest(const FString&)
	{
		auto* Lost = NewObject<USceneComponent>();
		auto* Other = NewObject<USceneComponent>();
		auto* Door = NewObject<USceneComponent>();
		auto* Prop = NewObject<USceneComponent>();
		FString Error;
		const auto First = Action(), Next = Action();
		FDreamSkillLeaseHandle Original, Active, Unrelated;
		FDreamSkillLeaseInfo Info;
		int32 Restores = 0;
		const FDreamSkillLeaseRequest DoorWrite[] = {{Door, TEXT("Control"), TEXT("Gate"), {}}};
		const FDreamSkillLeaseRequest Camera[] = {{Other, TEXT("Camera"), TEXT("Viewer"), {}}};
		FDreamSkillLeaseTable Table;
		const FDreamSkillLeaseRequest Pair[] = {
			{Door, TEXT("Control"), TEXT("Door"), [&](UObject&)
			{
				++Restores;
				FDreamSkillLeaseHandle Attempt;
				FString Why;
				TestTrue(TEXT("Retired before restore"), !Table.IsCurrent(Original) && !Table.Find(Door, TEXT("Control"), Info));
				TestFalse(TEXT("Cannot acquire during cleanup"), Table.Acquire(Other, Next, DoorWrite, Attempt, Why));
				TestFalse(TEXT("No recursive release"), Table.Release(Original));
				TestFalse(TEXT("Cannot release another batch"), Table.Release(Unrelated));
				Table.Reset();
				TestTrue(TEXT("Nested reset and prune are inert"), Table.Prune() == 0 && Table.IsCurrent(Unrelated));
			}},
			{Prop, TEXT("Attach"), TEXT("Prop"), [&](UObject&) { Restores += 10; }}
		};
		if (!TestTrue(TEXT("Initial reservations"), Table.Acquire(Other, Next, Camera, Unrelated, Error)
			&& Table.Acquire(Lost, First, Pair, Original, Error))) { return false; }
		Lost->MarkAsGarbage();
		TestTrue(TEXT("Expired owner immediately invalidates all its channels"), !Table.IsCurrent(Original)
			&& !Table.Find(Prop, TEXT("Attach"), Info) && Table.Num() == 1);
		TestTrue(TEXT("New acquisition prunes stale batch first"), Table.Acquire(Other, Next, DoorWrite, Active, Error)
			&& Restores == 11 && !Table.Release(Original) && Table.IsCurrent(Active));
		TestTrue(TEXT("Release new acquisition"), Table.Release(Active));
		if (!TestTrue(TEXT("Reuse pair"), Table.Acquire(Other, Next, Pair, Original, Error))) { return false; }
		Prop->MarkAsGarbage();
		TestTrue(TEXT("Losing one target retires batch and restores surviving target only"),
			!Table.IsCurrent(Original) && Table.Prune() == 1 && Restores == 12 && Table.Prune() == 0);
		TestTrue(TEXT("Expired target cannot be reserved"), !Table.Acquire(Other, Next, Pair, Active, Error)
			&& Table.Num() == 1 && Table.IsCurrent(Unrelated));
		return !HasAnyErrors();
	}
}
#endif
