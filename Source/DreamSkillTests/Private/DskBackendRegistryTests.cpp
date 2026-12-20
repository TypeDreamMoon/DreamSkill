// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillBackendRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillComponent.h"
#include "DreamSkillDefinition.h"
#include "DreamSkillMinimalBackend.h"
#include "DreamSkillProjectBackend.h"
#include "DskHostTests.h"
#include "DskPublish.h"
#include "DskTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Tests::BackendRegistry
{
	using FRegistry = FDreamSkillBackendRegistry;
	using EResult = EDreamSkillResult;

	static bool Compile(const FString& Field, Compiler::FCompiledSet& Out, TArray<Compiler::FIssue>& Issues)
	{
		return Compiler::CompileDraft(FPaths::ProjectDir() / TEXT(".tmp/Registry/BrushSet.dsks"), [&](const FString& Path, FString& Text)
		{
			if (Path.EndsWith(TEXT("/BrushSet.dsks")))
			{
				Text = TEXT("SkillSet BrushSet {\n") + Field + TEXT("\n Skills { Draw = Brush }\n}");
				return true;
			}
			if (!Path.EndsWith(TEXT("/Brush.dsk"))) { return false; }
			Text = TEXT("Skill Brush {\n Entry = Dip\n Cost { Ink = 2 }\n")
				TEXT(" Action Dip {\n Duration = 1s\n Cost { Ink = 1 }\n }\n")
				TEXT(" Action Paint {\n Duration = 500ms\n Cost { Ink = 2 }\n }\n}");
			return true;
		}, Out, Issues);
	}

	struct FScene
	{
		FDskTestWorld World;
		UDreamSkillComponent* Host = nullptr;
		UDreamSkillSet* Set = nullptr;

		bool Open(FAutomationTestBase& Test, const FString& Field)
		{
			Compiler::FCompiledSet Draft;
			TArray<Compiler::FIssue> Issues;
			if (!Compile(Field, Draft, Issues) || !Compiler::PublishSet(Draft, TEXT("/Game/BrushPreview"), false, Set, Issues))
			{
				Test.AddError(Issues.IsEmpty() ? TEXT("Brush fixture failed") : Issues[0].Diagnostic.Message);
				return false;
			}
			if (!World.Open(Test)) { return false; }
			Host = NewObject<UDreamSkillComponent>(World.Fighter);
			Host->RegisterComponent();
			Host->bAutoAdvance = false;
			return true;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNames, "DreamSkill.Runtime.BackendRegistry.Names",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FNames::RunTest(const FString&)
	{
		FScene Scene;
		if (!Scene.Open(*this, TEXT(""))) { return false; }
		auto Factory = [](UDreamSkillComponent& Host, const UDreamSkillSet&, FString&) -> UDreamSkillBackend*
		{
			return NewObject<UDreamSkillMinimalBackend>(&Host);
		};
		FString Error;
		for (const TCHAR* Name : { TEXT("None"), TEXT("A.B"), TEXT("3Invalid") })
		{
			Compiler::FCompiledSet Draft;
			TArray<Compiler::FIssue> Issues;
			TestTrue(Name, !Compile(FString(TEXT(" Backend = ")) + Name, Draft, Issues) && !Issues.IsEmpty()
				&& !UDreamSkillSet::IsBackendName(Name) && !FRegistry::Register(Name, Factory, Error).IsValid() && !Error.IsEmpty());
		}
		TestTrue(TEXT("Omitted backend requires explicit equipment"), Scene.Set->Backend.IsNone() && Scene.Set->Validate(Error)
			&& !FRegistry::Equip(*Scene.Host, Scene.Set, Error)
			&& Scene.Host->Equip(Scene.Set, NewObject<UDreamSkillMinimalBackend>(Scene.Host), Error));
		Scene.Host->Unequip();
		Scene.Set->Backend = TEXT("Minimal");
		TestTrue(TEXT("Built-in Minimal cannot be replaced"), FRegistry::IsRegistered(TEXT("Minimal"))
			&& !FRegistry::Register(TEXT("minimal"), Factory, Error).IsValid() && FRegistry::Equip(*Scene.Host, Scene.Set, Error));
		Scene.Host->Unequip();
		Scene.Set->Backend = TEXT("WrongFactory");
		TestFalse(TEXT("Missing factory"), FRegistry::Equip(*Scene.Host, Scene.Set, Error));
		TestFalse(TEXT("Null factory"), FRegistry::Register(Scene.Set->Backend, {}, Error).IsValid());
		const auto Token = FRegistry::Register(Scene.Set->Backend, Factory, Error);
		ON_SCOPE_EXIT { FRegistry::Unregister(Token); };
		TestTrue(TEXT("Wrong kind never equips"), Token.IsValid() && !FRegistry::Equip(*Scene.Host, Scene.Set, Error)
			&& !Error.IsEmpty() && Scene.Host->Query(TEXT("Draw")) == TEXT("Unequipped"));
		return !HasAnyErrors();
	}

	// Native project sample. This skill has one resource and no cooldown.
	struct FInk
	{
		float Balance = 5.f;
		bool bLocked = false;
		bool bDenyPayment = false;
		UDreamSkillProjectBackend* Adapter = nullptr;
		FDreamSkillRequest Last;
		TArray<FDreamSkillActionHandle> Finished, Cancelled;
		int32 Resets = 0;

		static float Price(const FDreamSkillRequest& In)
		{
			return (In.bInternal ? 0.f : In.Definition->Cost.FindRef(TEXT("Ink"))) + In.Action()->Cost.FindRef(TEXT("Ink"));
		}

		UDreamSkillBackend* Create(UDreamSkillComponent& Host, const UDreamSkillSet& Set)
		{
			FDreamSkillProjectHooks Hooks;
			Hooks.Validate = [this](const FDreamSkillRequest& In) -> FName
			{
				if (bLocked) { return TEXT("Locked"); }
				if (Balance < Price(In)) { return TEXT("Ink"); }
				return NAME_None;
			};
			Hooks.Commit = [this](const FDreamSkillRequest& In) -> FName
			{
				Last = In;
				if (bDenyPayment || Balance < Price(In)) { return TEXT("Payment"); }
				Balance -= Price(In);
				return NAME_None;
			};
			Hooks.End = [this](const FDreamSkillActionHandle& Handle, bool bCancelled)
			{
				(bCancelled ? Cancelled : Finished).Add(Handle);
			};
			Hooks.Reset = [this]() { ++Resets; };
			Adapter = UDreamSkillProjectBackend::Create(Host, Set.Backend, MoveTemp(Hooks));
			return Adapter;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProject, "DreamSkill.Runtime.BackendRegistry.Project",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FProject::RunTest(const FString&)
	{
		FInk Ink;
		FScene Scene;
		if (!Scene.Open(*this, TEXT(" Backend = InkLedger"))) { return false; }
		auto& Host = *Scene.Host;
		FString Error;
		const FName Slot = TEXT("Draw");
		auto Factory = [&Ink](UDreamSkillComponent& Owner, const UDreamSkillSet& Set, FString&) { return Ink.Create(Owner, Set); };
		const auto Token = FRegistry::Register(TEXT("InkLedger"), Factory, Error);
		ON_SCOPE_EXIT { FRegistry::Unregister(Token); };
		TestNull(TEXT("Incomplete hooks fail closed"), UDreamSkillProjectBackend::Create(Host, Scene.Set->Backend, {}));
		TestFalse(TEXT("No replacement by spelling variant"), FRegistry::Register(TEXT("INKLEDGER"), Factory, Error).IsValid());
		if (!Token.IsValid() || !FRegistry::Equip(Host, Scene.Set, Error)) { AddError(Error); return false; }
		Ink.bLocked = true;
		TestTrue(TEXT("Policy can veto entry"), Host.Request(Slot).Reason == TEXT("Locked") && Ink.Balance == 5.f);
		Ink.bLocked = false;
		TestTrue(TEXT("Preview cannot pay"), Host.Query(Slot).IsNone() && Ink.Balance == 5.f);
		if (!TestTrue(TEXT("Pay skill and first action"), Host.Request(Slot).Result == EResult::CommittedRunning && Ink.Balance == 2.f)) { return false; }
		const auto First = Host.Current();
		Ink.bDenyPayment = true;
		TestTrue(TEXT("Atomic denial retains the same action"), Host.EnterAction(First, TEXT("Paint")).Result == EResult::RejectedAlive
			&& Host.Current() == First && Ink.Balance == 2.f && Ink.Finished.IsEmpty());
		Ink.bDenyPayment = false;
		TestTrue(TEXT("Rejected payment cannot be replayed"), Ink.Adapter->Request(Ink.Last).Reason == TEXT("Duplicate"));
		TestTrue(TEXT("Internal handoff charges just the new action"), Host.EnterAction(First, TEXT("Paint")).Committed()
			&& Ink.Balance == 0.f && Ink.Finished.Num() == 1 && Ink.Finished[0] == First);
		const auto Second = Host.Current();
		Ink.Adapter->Stop(First, true);
		TestTrue(TEXT("Stale stop and replay cannot affect the winner"), Ink.Adapter->IsLive(Second)
			&& Ink.Adapter->Request(Ink.Last).Reason == TEXT("Duplicate") && Ink.Cancelled.IsEmpty());
		TestTrue(TEXT("Unload cancels only live generation"), FRegistry::Unregister(Token) && Ink.Cancelled.Num() == 1
			&& Ink.Cancelled[0] == Second && Ink.Resets == 1 && Host.Query(Slot) == TEXT("Unequipped") && Ink.Balance == 0.f);
		const auto Replacement = FRegistry::Register(Scene.Set->Backend, Factory, Error);
		ON_SCOPE_EXIT { FRegistry::Unregister(Replacement); };
		TestTrue(TEXT("Old token cannot retire a replacement"), Replacement.IsValid() && !FRegistry::Unregister(Token)
			&& FRegistry::Equip(Host, Scene.Set, Error) && Host.Query(Slot) == TEXT("Ink"));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnload, "DreamSkill.Runtime.BackendRegistry.Unload",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FUnload::RunTest(const FString&)
	{
		FScene Scene;
		if (!Scene.Open(*this, TEXT(" Backend = AsyncTest"))) { return false; }
		auto& Host = *Scene.Host;
		FString Error;
		UDskAsyncTestBackend* Adapter = nullptr;
		auto Factory = [&Adapter](UDreamSkillComponent& Owner, const UDreamSkillSet&, FString&) -> UDreamSkillBackend*
		{
			Adapter = NewObject<UDskAsyncTestBackend>(&Owner);
			return Adapter;
		};
		const auto Token = FRegistry::Register(Scene.Set->Backend, Factory, Error);
		ON_SCOPE_EXIT { FRegistry::Unregister(Token); };
		if (!Token.IsValid() || !FRegistry::Equip(Host, Scene.Set, Error)) { AddError(Error); return false; }
		auto* Other = NewObject<UDreamSkillComponent>(Scene.World.Fighter);
		Other->RegisterComponent();
		auto* First = Adapter;
		if (!FRegistry::Equip(*Other, Scene.Set, Error)) { AddError(Error); return false; }
		Other->Unequip();
		if (!Other->Equip(Scene.Set, Adapter, Error)) { AddError(Error); return false; }
		bool bRemoved = false;
		const auto Callback = Host.OnStarted.AddLambda([&](FDreamSkillActionHandle) { bRemoved = FRegistry::Unregister(Token); });
		const bool bStarted = Host.Request(TEXT("Draw")).Committed();
		Host.OnStarted.Remove(Callback);
		TestTrue(TEXT("Reentrant removal rejected"), bStarted && !bRemoved && FRegistry::IsRegistered(Scene.Set->Backend));
		const auto Active = Host.Current();
		First->bPending = true;
		TestTrue(TEXT("Pending handoff"), Host.EnterAction(Active, TEXT("Paint")).Result == EResult::Pending);
		const auto Id = Host.Snapshot().PendingId;
		TestTrue(TEXT("Unload aborts pending and stops running"), FRegistry::Unregister(Token) && !Host.IsActiveSkill() && !Host.HasPending()
			&& Id.IsValid() && First->Aborts.Num() == 1 && First->Aborts[0] == Id && First->Stops.Num() == 1 && First->Stops[0] == Active);
		TestTrue(TEXT("Manual re-equip survives old registry shutdown"), Adapter->bEquipped && Other->Request(TEXT("Draw")).Committed());
		Other->Unequip();
		return !HasAnyErrors();
	}
}
#endif
