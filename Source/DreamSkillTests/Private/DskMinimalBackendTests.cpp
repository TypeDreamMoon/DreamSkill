// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillMinimalBackend.h"
#include "DskTestExamples.h"
#include "DreamSkillComponent.h"
#include "DreamSkillLeases.h"
#include "DreamSkillRoles.h"
#include "DskPublish.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Tests/AutomationCommon.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Minimal
{
	using EResult = EDreamSkillResult;
	static const FString ShieldCall = TEXT("ApplyEffect(Shield, Hero, 30)");
	static const FString DoorCall = TEXT("Emit(Door.Unlocked)");

	static UObject* Read(const FDreamSkillRequest& Request, FName Role)
	{
		TArray<FDreamSkillRoleValue> Values;
		return Request.ReadRole(Role, Values) && Values.Num() == 1 ? Values[0].Object.Get() : nullptr;
	}

	struct FHost
	{
		UDreamSkillComponent* Skills = nullptr;
		UDreamSkillMinimalBackend* Backend = nullptr;
		float Shield = 0.f;
		int32 DoorEvents = 0;
		FDreamSkillRequest Last;
	};

	struct FScene
	{
		FTestWorldWrapper World;
		UDreamSkillSet* Set = nullptr;
		USceneComponent *Left = nullptr, *Right = nullptr, *Hinge = nullptr;
		TSharedPtr<FDreamSkillLeaseTable> Shared = MakeShared<FDreamSkillLeaseTable>();
		FHost First, Second;

		~FScene()
		{
			for (auto* Host : { &First, &Second })
			{
				if (IsValid(Host->Skills)) { Host->Skills->Unequip(); }
			}
		}

		bool Equip(FHost& Host, FAutomationTestBase& Test)
		{
			auto* Owner = World.GetTestWorld()->SpawnActor<AActor>();
			if (!Owner) { return false; }
			Host.Skills = NewObject<UDreamSkillComponent>(Owner);
			Host.Skills->RegisterComponent();
			Host.Skills->bAutoAdvance = false;
			Host.Backend = NewObject<UDreamSkillMinimalBackend>(Host.Skills);
			Host.Backend->Resources.Add(TEXT("Charge"), 1.f);
			Host.Backend->CanCommit = [](const FDreamSkillRequest& Request) -> FName
			{
				if (Request.Slot != TEXT("Unlock")) { return NAME_None; }
				auto* A = Cast<UActorComponent>(Read(Request, TEXT("Left")));
				auto* B = Cast<UActorComponent>(Read(Request, TEXT("Right")));
				if (!A || !B || A == B || !A->IsActive() || !B->IsActive()) { return TEXT("Switches"); }
				return NAME_None;
			};
			Host.Backend->Effects.Add(ShieldCall, [&Host](const FDreamSkillRequest& Request)
			{
				if (Read(Request, TEXT("Hero")) != Host.Skills->GetOwner()) { return false; }
				Host.Shield += 30.f;
				return true;
			});
			Host.Backend->Effects.Add(DoorCall, [&Host](const FDreamSkillRequest& Request)
			{
				auto* Door = Cast<USceneComponent>(Read(Request, TEXT("Hinge")));
				if (!Door) { return false; }
				Door->SetRelativeRotation(FRotator(0., 90., 0.));
				Host.Last = Request;
				++Host.DoorEvents;
				return true;
			});
			Host.Skills->Execute = Host.Backend->MakeExecutor();
			FString Error;
			if (!Host.Skills->Equip(Set, Host.Backend, Error)) { Test.AddError(Error); return false; }
			Host.Skills->BindRoles([this](const FDreamSkillActionHandle&, const FDreamSkillRoleDeclaration& Role,
				TArray<FDreamSkillRoleValue>& Out, FString&)
			{
				const bool bLeft = Role.Source == TEXT("SwitchLeft"), bRight = Role.Source == TEXT("SwitchRight");
				if (!bLeft && !bRight && Role.Source != TEXT("DoorHinge")) { return false; }
				auto& Value = Out.AddDefaulted_GetRef();
				Value.Id = bLeft ? 11 : bRight ? 12 : 13;
				Value.Object = bLeft ? Left : bRight ? Right : Hinge;
				return true;
			}, Shared);
			return true;
		}

		bool Start(FAutomationTestBase& Test)
		{
			Compiler::FCompiledSet Compiled;
			TArray<Compiler::FIssue> Issues;
			const FString Path = UE::DreamSkill::Tests::ExampleRoot() / TEXT("Minimal/Minimal.dsks");
			if (!Compiler::CompileSet(Path, Compiled, Issues) ||
				!Compiler::PublishSet(Compiled, TEXT("/Game/DreamSkillMinimalTest"), false, Set, Issues))
			{
				Test.AddError(Issues.IsEmpty() ? TEXT("Minimal example publication failed.") : Issues[0].Diagnostic.Message);
				return false;
			}
			if (!Test.TestTrue(TEXT("Direct, tree-free set with no animation or performance"),
				Set && Set->Tree.IsNone() && Set->Inputs.IsEmpty() && Set->Channels.IsEmpty() && Set->Stages.IsEmpty() &&
				Set->Backend == TEXT("Minimal") && Set->Skills.Num() == 2 && World.CreateTestWorld(EWorldType::Game))) { return false; }
			auto* Mechanism = World.GetTestWorld()->SpawnActor<AActor>();
			if (!Mechanism) { return false; }
			Hinge = NewObject<USceneComponent>(Mechanism);
			Mechanism->SetRootComponent(Hinge);
			Hinge->RegisterComponent();
			Left = NewObject<USceneComponent>(Mechanism);
			Right = NewObject<USceneComponent>(Mechanism);
			for (auto* Switch : { Left, Right })
			{
				Switch->SetupAttachment(Hinge);
				Switch->RegisterComponent();
				Switch->SetActive(false);
			}
			return Equip(First, Test) && Equip(Second, Test);
		}
	};

	static FDreamSkillReply Damage(FHost& Host, int32 Event, int64 Now, double Roll)
	{
		Host.Backend->NowMs = Now;
		FDreamSkillContext Context;
		Context.Event = TEXT("Combat.Damaged");
		Context.EventId = FGuid(0, 0, 0, Event);
		Context.bSelfTarget = true;
		Context.FinalDamage = 10.;
		return Host.Skills->Trigger(TEXT("Ward"), Context, Roll);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMinimalShield, "DreamSkill.Runtime.Minimal.ShieldReplay",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMinimalShield::RunTest(const FString&)
	{
		FScene Scene;
		if (!Scene.Start(*this)) { return false; }
		// Replay exactly the same authoritative event IDs, timestamps and rolls on independent hosts.
		for (FHost* Host : { &Scene.First, &Scene.Second })
		{
			TestTrue(TEXT("Passive requires an event"), Host->Skills->Request(TEXT("Ward")).Reason == TEXT("WrongActivation"));
			TestTrue(TEXT("One instantaneous grant, no foreground"), Damage(*Host, 1, 0, 0.1).Result == EResult::CommittedFinished &&
				Host->Shield == 30.f && !Host->Skills->IsActiveSkill() && Scene.Shared->Num() == 0);
			TestTrue(TEXT("Duplicate, cooldown and probability reject without another effect"),
				Damage(*Host, 1, 10, 0.1).Reason == TEXT("DuplicateEvent") && Damage(*Host, 2, 999, 0.1).Reason == TEXT("Cooldown") &&
				Damage(*Host, 3, 1000, 0.5).Reason == TEXT("Chance") && Damage(*Host, 3, 1000, 0.1).Reason == TEXT("DuplicateEvent") &&
				Host->Shield == 30.f);
			TestTrue(TEXT("Clock boundary accepts a new event"), Damage(*Host, 4, 1000, 0.1).Committed() && Host->Shield == 60.f);
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMinimalDoor, "DreamSkill.Runtime.Minimal.DoorContention",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMinimalDoor::RunTest(const FString&)
	{
		FScene Scene;
		if (!Scene.Start(*this)) { return false; }
		auto& A = Scene.First;
		auto& B = Scene.Second;
		const FName Slot = TEXT("Unlock"), Charge = TEXT("Charge");
		Scene.Left->SetActive(true);
		TestTrue(TEXT("A single switch cannot unlock or pay"), A.Skills->Request(Slot).Reason == TEXT("Switches") &&
			A.Backend->Resources[Charge] == 1.f && A.DoorEvents == 0 && Scene.Shared->Num() == 0);
		Scene.Right->SetActive(true);
		TestTrue(TEXT("A preview does not pay or hold the hinge"), A.Skills->Query(Slot).IsNone() &&
			A.Backend->Resources[Charge] == 1.f && Scene.Shared->Num() == 0);
		if (!TestTrue(TEXT("Both switches open the door"), A.Skills->Request(Slot).Result == EResult::CommittedRunning &&
			A.DoorEvents == 1 && FMath::IsNearlyEqual(Scene.Hinge->GetRelativeRotation().Yaw, 90.) &&
			A.Backend->Resources[Charge] == 0.f && Scene.Shared->Num() == 1)) { return false; }
		const auto First = A.Skills->Current();
		TestTrue(TEXT("Simultaneous second writer loses before paying"), !B.Skills->Request(Slot).Committed() &&
			B.Backend->Resources[Charge] == 1.f && B.DoorEvents == 0 && Scene.Shared->Num() == 1);
		const TArray<FString> Calls{ DoorCall };
		TestTrue(TEXT("Replaying either half of the commit is inert"), A.Backend->Request(A.Last).Reason == TEXT("Duplicate") &&
			!A.Skills->Execute(A.Last, Calls) && A.DoorEvents == 1);
		TestTrue(TEXT("An instant shield cannot steal the active timer"), Damage(A, 10, 0, 0.1).Committed() &&
			A.Shield == 30.f && A.Skills->Current() == First && A.Backend->IsLive(First) && Scene.Shared->Num() == 1);
		TestTrue(TEXT("Manual time and completion release the write lease"), A.Skills->AdvanceTo(First, 250) &&
			A.Skills->Stop(First, false) && !A.Backend->IsLive(First) && Scene.Shared->Num() == 0);
		TestTrue(TEXT("Insufficient funds cannot start again"), A.Skills->Request(Slot).Reason == TEXT("Cost") && A.DoorEvents == 1);
		TestTrue(TEXT("Next owner can commit after release"), B.Skills->Request(Slot).Committed() && B.DoorEvents == 1);
		const auto Second = B.Skills->Current();
		B.Backend->Stop(First, true);
		TestTrue(TEXT("A stale handle cannot stop the next owner"), B.Backend->IsLive(Second));
		B.Skills->Unequip();
		TestTrue(TEXT("Unequip clears execution and closures without refund"), !B.Backend->IsLive(Second) &&
			B.Backend->Effects.IsEmpty() && B.Backend->Resources[Charge] == 0.f && Scene.Shared->Num() == 0);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMinimalEffects, "DreamSkill.Runtime.Minimal.EffectPolicy",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMinimalEffects::RunTest(const FString&)
	{
		FScene Scene;
		if (!Scene.Start(*this)) { return false; }
		auto& A = Scene.First;
		Scene.Left->SetActive(true);
		Scene.Right->SetActive(true);
		A.Backend->Effects.Remove(DoorCall);
		TestTrue(TEXT("Unimplemented effect rejects before payment"), A.Skills->Request(TEXT("Unlock")).Reason == TEXT("MissingEffect") &&
			A.Backend->Resources[TEXT("Charge")] == 1.f && Scene.Shared->Num() == 0);
		A.Backend->Effects.Add(DoorCall, [](const FDreamSkillRequest&) { return false; });
		TestTrue(TEXT("Explicit post-commit fault does not refund or leave a live action"),
			A.Skills->Request(TEXT("Unlock")).Result == EResult::Faulted && A.Backend->Resources[TEXT("Charge")] == 0.f &&
			!A.Skills->IsActiveSkill() && A.Skills->IsRecovering() && Scene.Shared->Num() == 0);
		return !HasAnyErrors();
	}
}
#endif
