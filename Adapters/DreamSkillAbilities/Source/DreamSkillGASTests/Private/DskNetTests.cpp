// Copyright DreamMoon. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && DSK_WITH_TREE

#include "DreamSkillComponent.h"
#include "DreamSkillGASBackend.h"
#include "DreamSkillNetComponent.h"
#include "DreamSkillRouter.h"
#include "DskGasFixture.h"
#include "DskNetFixture.h"
#include "DskTreeCompiler.h"
#include "Misc/AutomationTest.h"
#include "StateTree.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UE::DreamSkill::Tests::Net
{
	// Standalone world, real native StateTree and GAS. ProcessEvent injects the one-argument
	// RPC payload locally to exercise protocol checks independently of a transport.
	struct FFixture
	{
		FDskGasFixture World;
		TStrongObjectPtr<UDreamSkillSet> Set;
		TStrongObjectPtr<UStateTree> Tree;
		UDreamSkillComponent* Host = nullptr;
		UDreamSkillRouter* Router = nullptr;
		UDreamSkillNetComponent* Link = nullptr;
		TArray<FGuid> Previews, Resolutions;
		TArray<FName> Reasons;

		~FFixture()
		{
			if (Link)
			{
				Link->Shutdown();
				Link->OnPrediction.Clear();
				Link->OnResolution.Clear();
			}
			if (Host) { Host->Unequip(); }
		}

		bool Start(FAutomationTestBase& Test)
		{
			FString Error;
			if (!Link->StartAuthority(Host, Router, Set.Get(), Tree.Get(), Error)) { Test.AddError(Error); return false; }
			return true;
		}

		bool RestartAfterInterruption(FAutomationTestBase& Test)
		{
			FString Error;
			if (!Test.TestTrue(TEXT("Reconnection alone cannot exit recovery"),
				Host->IsRecovering() && !Link->StartAuthority(Host, Router, Set.Get(), Tree.Get(), Error)
				&& Error.Contains(TEXT("Recover()")) && Host->IsRecovering()
				&& !Link->Snapshot().Session.IsValid() && Router->State().IsNone())) { return false; }
			return Test.TestTrue(TEXT("Server authorizes recovery before rebinding"), Host->Recover())
				&& Start(Test) && Test.TestTrue(TEXT("New session starts idle"),
					Link->Snapshot().Session.IsValid() && Link->Snapshot().State == TEXT("Idle"));
		}

		bool Open(FAutomationTestBase& Test)
		{
			if (!World.Open(Test)) { return false; }
			Set.Reset(MakeDskNetSet(World.Fighter));
			TArray<Compiler::FIssue> Issues;
			UStateTree* Graph = nullptr;
			if (!Compiler::BuildSkillTree(*Set, {}, false, Graph, Issues))
			{
				for (const auto& Issue : Issues) { Test.AddError(Issue.Diagnostic.Message); }
				return false;
			}
			Tree.Reset(Graph);
			Host = NewObject<UDreamSkillComponent>(World.Fighter);
			Host->RegisterComponent();
			Router = NewObject<UDreamSkillRouter>(World.Fighter);
			Router->RegisterComponent();
			FString Error;
			if (!Host->Equip(Set.Get(), World.MakeBackend(), Error)) { Test.AddError(Error); return false; }
			Link = NewObject<UDreamSkillNetComponent>(World.Fighter);
			Link->RegisterComponent();
			Link->bAutoStep = false;
			Link->OnPrediction.AddLambda([this](FGuid Id, FName, bool) { Previews.Add(Id); });
			Link->OnResolution.AddLambda([this](FGuid Id, FName Reason, const FDreamSkillNetState&)
			{
				Resolutions.Add(Id);
				Reasons.Add(Reason);
			});
			return Start(Test);
		}

		FDreamSkillNetInput Packet(uint32 Sequence) const
		{
			const auto& State = Link->Snapshot();
			FDreamSkillNetInput Input;
			Input.Sequence = Sequence;
			Input.Session = State.Session;
			Input.Contract = State.Contract;
			Input.Execution = State.Execution;
			Input.Generation = State.Generation;
			Input.Revision = State.Revision;
			Input.SampleMs = State.ServerMs;
			return Input;
		}

		void Inject(FDreamSkillNetInput Input)
		{
			Link->ProcessEvent(Link->FindFunctionChecked(TEXT("ServerInput")), &Input);
		}

		void Deliver(uint32 Sequence, const FDreamSkillNetState& Result)
		{
			auto* Function = Link->FindFunctionChecked(TEXT("ClientResult"));
			FStructOnScope Params(Function);
			uint8* Memory = Params.GetStructMemory();
			FindFProperty<FUInt32Property>(Function, TEXT("Sequence"))->SetPropertyValue_InContainer(Memory, Sequence);
			*FindFProperty<FStructProperty>(Function, TEXT("Result"))->ContainerPtrToValuePtr<FDreamSkillNetState>(Memory) = Result;
			Link->ProcessEvent(Function, Memory);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskNetCallbacks, "DreamSkill.Net.Authority.StaleCallbacks",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskNetCallbacks::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		const auto Old = F.Link->Snapshot();
		F.Link->Shutdown();
		if (!F.Start(*this)) { return false; }
		const auto Idle = F.Link->Snapshot();
		const FGuid First = F.Link->PredictInput(TEXT("IA_Light"));
		F.Deliver(1, Old);
		TestTrue(TEXT("Sequence reuse across sessions cannot confirm the new owner"), First.IsValid()
			&& F.Resolutions.IsEmpty() && F.Link->Snapshot().Session == Idle.Session);
		if (!F.Link->StepAuthority(0)) { return false; }
		const auto Active = F.Link->Snapshot();
		F.Deliver(1, Active);
		TestTrue(TEXT("Duplicate confirmation ignored"), F.Resolutions.Num() == 1 && F.Resolutions[0] == First);
		const FGuid Second = F.Link->PredictInput(TEXT("IA_Light"));
		F.Deliver(2, Idle);
		TestTrue(TEXT("Old revision can only retire its own preview"), F.Resolutions.Num() == 2
			&& F.Resolutions[1] == Second && F.Reasons[1] == TEXT("Superseded")
			&& F.Link->Snapshot().Execution == Active.Execution && F.Host->IsActiveSkill());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskNetPrediction, "DreamSkill.Net.Authority.PredictAndRelease",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskNetPrediction::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		const auto* Send = F.Link->FindFunctionChecked(TEXT("ServerInput"));
		const auto* Receive = F.Link->FindFunctionChecked(TEXT("ClientResult"));
		TestTrue(TEXT("Replicated component with directed RPCs"), F.Link->GetIsReplicated()
			&& Send->HasAllFunctionFlags(FUNC_Net | FUNC_NetServer | FUNC_NetReliable)
			&& Receive->HasAllFunctionFlags(FUNC_Net | FUNC_NetClient | FUNC_NetReliable));
		TestFalse(TEXT("An event cannot be used as an input"), F.Link->PredictInput(TEXT("Combat.Death")).IsValid());
		TestFalse(TEXT("No release without a press"), F.Link->PredictInput(TEXT("IA_Light"), true).IsValid());
		const FGuid Press = F.Link->PredictInput(TEXT("IA_Light"));
		TestTrue(TEXT("Only reversible preview before arbitration"), Press.IsValid() && F.Previews.Num() == 1
			&& F.Previews[0] == Press && F.Resolutions.IsEmpty() && F.World.Attributes->GetMana() == 100.f);
		if (!TestTrue(TEXT("One charge and confirmation"), F.Link->StepAuthority(0)
			&& F.Link->Snapshot().Action == TEXT("A1") && F.Link->Snapshot().Execution == F.Host->Current().ExecutionId
			&& F.Link->Snapshot().Generation == 1 && F.Resolutions.Num() == 1 && F.Resolutions[0] == Press
			&& F.Reasons[0].IsNone() && F.World.Attributes->GetMana() == 95.f)) { return false; }
		auto Replay = F.Packet(1);
		Replay.ReleaseOf = 1;
		F.Inject(Replay);
		TestTrue(TEXT("Duplicate sequence cannot release"), F.Link->StepAuthority(10) && F.Router->Consumed() == 1);
		const FGuid Release = F.Link->PredictInput(TEXT("IA_Light"), true);
		TestTrue(TEXT("Release references the accepted press across generations"), F.Link->StepAuthority(20)
			&& F.Link->Snapshot().Execution == Replay.Execution && F.Link->Snapshot().Generation == 2
			&& F.Link->Snapshot().Action == TEXT("A2") && F.Router->Consumed() == 2 && F.Resolutions.Num() == 2
			&& F.Resolutions[1] == Release && F.Reasons[1].IsNone() && F.World.Attributes->GetMana() == 95.f);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskNetRefusal, "DreamSkill.Net.Authority.RefusalAndCleanup",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskNetRefusal::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		F.World.Attributes->SetMana(0.f);
		const FGuid Denied = F.Link->PredictInput(TEXT("IA_Light"));
		TestTrue(TEXT("Insufficient mana is retriable until buffer expiry"),
			F.Link->StepAuthority(0) && F.Link->StepAuthority(179) && F.Resolutions.IsEmpty());
		TestTrue(TEXT("Undo exactly one rejected preview"), F.Link->StepAuthority(180) && F.Resolutions.Num() == 1
			&& F.Resolutions[0] == Denied && !F.Reasons[0].IsNone() && !F.Host->IsActiveSkill());
		const FGuid Retry = F.Link->PredictInput(TEXT("IA_Light"));
		if (!F.Link->StepAuthority(200)) { return false; }
		F.World.Attributes->SetMana(20.f);
		TestTrue(TEXT("Server retries buffered input after recovery"), F.Link->StepAuthority(250)
			&& F.Resolutions.Num() == 2 && F.Resolutions[1] == Retry && F.Reasons[1].IsNone()
			&& F.Host->IsActiveSkill() && F.World.Attributes->GetMana() == 15.f);
		const FGuid Outstanding = F.Link->PredictInput(TEXT("IA_Light"));
		F.Link->Shutdown();
		TestTrue(TEXT("Disconnect retires preview, ability and router"), F.Resolutions.Num() == 3
			&& F.Resolutions[2] == Outstanding && !F.Reasons[2].IsNone() && !F.Link->Snapshot().Session.IsValid()
			&& !F.Host->IsActiveSkill() && F.Router->State().IsNone());
		if (!F.RestartAfterInterruption(*this)) { return false; }
		TestTrue(TEXT("Fresh input after reconnect pays once"), F.Link->PredictInput(TEXT("IA_Light")).IsValid()
			&& F.Link->StepAuthority(0) && F.Router->Consumed() == 1 && F.World.Attributes->GetMana() == 10.f);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskNetIngress, "DreamSkill.Net.Authority.Ingress",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskNetIngress::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		const auto Old = F.Packet(88);
		F.Link->Shutdown();
		if (!F.Start(*this)) { return false; }
		F.Inject(Old);
		auto Contract = F.Packet(1);
		Contract.Contract = FGuid::NewGuid();
		F.Inject(Contract);
		auto Time = F.Packet(2);
		Time.SampleMs = MAX_int64;
		F.Inject(Time);
		auto Binding = F.Packet(3);
		Binding.Binding = 255;
		F.Inject(Binding);
		auto Stale = F.Packet(4);
		++Stale.Revision;
		F.Inject(Stale);
		auto Generation = F.Packet(5);
		++Generation.Generation;
		F.Inject(Generation);
		F.Inject(F.Packet(2));
		TestTrue(TEXT("Old session, version, time, binding, source and reordered packet rejected"),
			F.Link->StepAuthority(0) && F.Router->Consumed() == 0 && F.World.Attributes->GetMana() == 100.f);
		F.Inject(F.Packet(6));
		TestTrue(TEXT("Valid reflected packet still activates exactly once"),
			F.Link->StepAuthority(1) && F.Router->Consumed() == 1 && F.World.Attributes->GetMana() == 95.f);
		auto Late = F.Packet(7);
		Late.ReleaseOf = 6;
		F.Inject(Late);
		TestTrue(TEXT("Server-only death wins over a valid release"), F.Router->Push(TEXT("Combat.Death"), 2)
			&& F.Link->StepAuthority(2) && F.Link->Snapshot().State == TEXT("Dead") && !F.Host->IsActiveSkill()
			&& F.World.Attributes->GetMana() == 95.f);
		F.Link->Shutdown();
		if (!F.RestartAfterInterruption(*this)) { return false; }
		for (uint32 Seq = 1; Seq <= 16; ++Seq)
		{
			auto Invalid = F.Packet(Seq);
			Invalid.Binding = 255;
			F.Inject(Invalid);
		}
		F.Inject(F.Packet(17));
		TestTrue(TEXT("Burst limit applies even to malformed packets"), F.Link->StepAuthority(0)
			&& F.Router->Consumed() == 0 && F.World.Attributes->GetMana() == 95.f);
		return !HasAnyErrors();
	}
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskPredictionCursor, "DreamSkill.Net.Prediction.Reconcile",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDskPredictionCursor::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		F.World.Attributes->SetMana(0.f);
		const FGuid Denied = F.Link->PredictInput(TEXT("IA_Light"));
		auto Cursor = F.Link->PresentationCursor();
		TestTrue(TEXT("A reversible preview has no authority or charge"), Denied.IsValid() && Cursor.Prediction == Denied
			&& Cursor.State == TEXT("Sword.A1") && Cursor.Replayed == 1 && F.Link->Snapshot().State == TEXT("Idle")
			&& F.World.Attributes->GetMana() == 0.f && !F.Host->IsActiveSkill());
		if (!F.Link->StepAuthority(0) || !F.Link->StepAuthority(180)) { return false; }
		Cursor = F.Link->PresentationCursor();
		TestTrue(TEXT("Denial restores authoritative pose and invalidates held press"), Cursor.State == TEXT("Idle")
			&& !Cursor.Prediction.IsValid() && !Cursor.Unresolved && F.Resolutions.Num() == 1 &&
			F.Reasons[0] == TEXT("Cost") && !F.Link->PredictInput(TEXT("IA_Light"), true).IsValid());
		F.World.Attributes->SetMana(100.f);
		const auto Press = F.Link->PredictInput(TEXT("IA_Light"));
		const auto Release = F.Link->PredictInput(TEXT("IA_Light"), true);
		Cursor = F.Link->PresentationCursor();
		TestTrue(TEXT("Immediate tap predicts press and release in order"), Press.IsValid() && Release.IsValid()
			&& Cursor.State == TEXT("Sword.A2") && Cursor.Replayed == 2 && Cursor.Unresolved == 2 && Cursor.Prediction == Release);
		if (!F.Link->StepAuthority(190)) { return false; }
		Cursor = F.Link->PresentationCursor();
		TestTrue(TEXT("First receipt rebases exactly its paired release"), F.Link->Snapshot().State == TEXT("Sword.A1")
			&& F.Resolutions.Num() == 2 && F.Resolutions[1] == Press && Cursor.State == TEXT("Sword.A2") &&
			Cursor.Unresolved == 1 && Cursor.Replayed == 1 && Cursor.Prediction == Release);
		if (!F.Link->StepAuthority(215)) { return false; }
		Cursor = F.Link->PresentationCursor();
		TestTrue(TEXT("Final receipt settles the cursor and pays once"), F.Resolutions.Num() == 3
			&& F.Resolutions[2] == Release && F.Reasons[2].IsNone() && !Cursor.Prediction.IsValid()
			&& Cursor.State == TEXT("Sword.A2") && F.Router->ConsumedInputs() == 2 && F.World.Attributes->GetMana() == 95.f);
		++F.Set->Version;
		TestTrue(TEXT("An incompatible live publication cannot confirm or emit"), F.Link->PresentationCursor().State.IsNone()
			&& !F.Link->PredictInput(TEXT("IA_Light")).IsValid() && !F.Link->StepAuthority(225)
			&& !F.Link->Snapshot().Session.IsValid() && !F.Host->IsActiveSkill());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskPredictionReleaseRace, "DreamSkill.Net.Prediction.ReleaseRace",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDskPredictionReleaseRace::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		const auto Pending = F.Packet(1);
		auto Spoof = F.Packet(2);
		Spoof.ReleaseOf = 1;
		Spoof.Execution = FGuid::NewGuid();
		auto Quick = F.Packet(3);
		Quick.ReleaseOf = 1;
		F.Inject(Pending);
		if (!F.Link->StepAuthority(0)) { return false; }
		const auto Pressed = F.Link->Snapshot();
		F.Inject(Spoof);
		if (!F.Link->StepAuthority(5)) { return false; }
		TestTrue(TEXT("Same sequence but unrelated execution denied"), F.Router->ConsumedInputs() == 1 &&
			F.Link->Snapshot().State == TEXT("Sword.A1"));
		F.Inject(Quick);
		if (!F.Link->StepAuthority(10)) { return false; }
		TestTrue(TEXT("Release from the press's source may arrive one transition late"),
			F.Router->ConsumedInputs() == 2 && F.Link->Snapshot().State == TEXT("Sword.A2"));
		Quick.Sequence++;
		F.Inject(Quick);
		if (!F.Link->StepAuthority(15)) { return false; }
		TestTrue(TEXT("Release path cannot be reused"), F.Router->ConsumedInputs() == 2 &&
			F.World.Attributes->GetMana() == 95.f);
		F.Link->Shutdown();
		if (!F.RestartAfterInterruption(*this)) { return false; }
		const auto Fresh = F.Link->Snapshot();
		auto* Property = FindFProperty<FStructProperty>(F.Link->GetClass(), TEXT("ReplicatedState"));
		auto* State = Property->ContainerPtrToValuePtr<FDreamSkillNetState>(F.Link);
		*State = Pressed;
		F.Link->ProcessEvent(F.Link->FindFunctionChecked(TEXT("OnRep_State")), nullptr);
		TestTrue(TEXT("A stale replicated session cannot replace the new one"),
			Fresh.Epoch > Pressed.Epoch && F.Link->Snapshot().Session == Fresh.Session &&
			F.Link->PresentationCursor().State == TEXT("Idle"));
		*State = Fresh;
		return !HasAnyErrors();
	}
}
#endif
