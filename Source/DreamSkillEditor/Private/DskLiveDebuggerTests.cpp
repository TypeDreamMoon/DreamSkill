// Copyright DreamMoon. All Rights Reserved.

#include "SDskLiveDebugger.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskLiveCapture.h"
#include "DreamSkillProjectBackend.h"
#include "DskPublish.h"
#include "DskTreeCompiler.h"
#include "SDskReplay.h"
#include "Components/SphereComponent.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"
#include "StateTree.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiveDebuggerPanel, "DreamSkill.Editor.LiveDebugger",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FLiveDebuggerPanel::RunTest(const FString& Parameters)
	{
		const auto Panel = SNew(SDskLiveDebugger).Workspace(MakeShared<FWorkspace>());
		Panel->SlatePrepass(1.f);
		const auto Capture = MakeShared<FLiveCapture>();
		FString Path;
		TestFalse(TEXT("Never attach to the CDO"), Capture->Attach(GetMutableDefault<UDreamSkillComponent>()));
		TestFalse(TEXT("No empty capture written"), Capture->Export(Path));
		Capture->Freeze(true);
		Capture->Poll();
		TestTrue(TEXT("Frozen offline inspector is safe"), Capture->Frozen() && Capture->History().IsEmpty());
		TSharedPtr<FJsonObject> Json;
		TestTrue(TEXT("Valid JSON envelope"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Capture->Json()), Json)
			&& Json->GetStringField(TEXT("schema")) == TEXT("DreamSkill.PIE.1") && Json->GetArrayField(TEXT("events")).IsEmpty());
		return true;
	}

	class FInspectPlayingHost final : public IAutomationLatentCommand
	{
	public:
		explicit FInspectPlayingHost(FAutomationTestBase* In) : Test(In) {}
		virtual bool Update() override
		{
			UWorld* World = GEditor->PlayWorld;
			if (!World || !World->HasBegunPlay())
			{
				if (FPlatformTime::Seconds() < Deadline) { return false; }
				Test->AddError(TEXT("Timed out waiting for PIE."));
				return true;
			}

			const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
			FWorkspace Document;
			FString Error;
			if (!Plugin || !Document.Open(Plugin->GetBaseDir() / TEXT("Examples/Training/Training.dsks"), Error))
			{
				Test->AddError(TEXT("Training fixture unavailable: ") + Error);
				return true;
			}
			TArray<Compiler::FIssue> Issues;
			UDreamSkillSet* Set = nullptr;
			if (!Compiler::PublishSet(Document.Set(), TEXT("/Game/DreamSkillPreview"), false, Set, Issues))
			{
				Test->AddError(TEXT("Cannot publish transient training set."));
				return true;
			}
			TStrongObjectPtr<UDreamSkillSet> Keep(Set);
			// Add a real one-shot collision query to the transient first action only.
			Set->Backend = TEXT("Probe");
			auto& Definition = Set->Skills.FindChecked(TEXT("Step"))->Definition;
			auto& Hit = Definition.Hits.AddDefaulted_GetRef();
			Hit.Id = TEXT("Contact");
			Hit.Origin = TEXT("Self");
			Hit.RadiusCm = 100.f;
			for (auto& Action : Definition.Actions)
			{
				if (Action.Id == Definition.Entry)
				{
					auto& Event = Action.HitEvents.AddDefaulted_GetRef();
					Event.Hit = Hit.Id;
					Event.StartMs = 80;
				}
			}
			UStateTree* Tree = nullptr;
			if (!Compiler::BuildSkillTree(*Set, {}, false, Tree, Issues))
			{
				if (!Issues.IsEmpty() && Issues.Last().Diagnostic.Code == TEXT("DSK7200"))
				{
					Test->AddWarning(TEXT("PIE route fixture requires DreamTree."));
					return true;
				}
				Test->AddError(Issues.IsEmpty() ? FString(TEXT("Tree compilation failed.")) : Issues.Last().Diagnostic.Message);
				return true;
			}
			TStrongObjectPtr<UStateTree> KeepTree(Tree);
			auto* Actor = World->SpawnActor<AActor>();
			auto* Target = World->SpawnActor<AActor>();
			ON_SCOPE_EXIT { if (Actor) { Actor->Destroy(); } if (Target) { Target->Destroy(); } };
			if (!Test->TestTrue(TEXT("PIE actors"), Actor && Target)) { return true; }

			auto* Shape = NewObject<USphereComponent>(Target);
			Target->SetRootComponent(Shape);
			Shape->InitSphereRadius(20.f);
			Shape->SetCollisionObjectType(ECC_Pawn);
			Shape->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			Shape->SetCollisionResponseToAllChannels(ECR_Block);
			Shape->RegisterComponent();
			Target->SetActorLocation(FVector(40, 0, 0));
			auto* Host = NewObject<UDreamSkillComponent>(Actor);
			Host->RegisterComponent();
			auto* Router = NewObject<UDreamSkillRouter>(Actor);
			Router->RegisterComponent();
			auto* Driver = NewObject<UDreamSkillCombatComponent>(Actor);
			Driver->RegisterComponent();
			bool bDeny = false;
			FDreamSkillProjectHooks Policy;
			Policy.Validate = [&bDeny](const FDreamSkillRequest&) -> FName { return bDeny ? FName(TEXT("Cost")) : NAME_None; };
			Policy.Commit = [](const FDreamSkillRequest&) -> FName { return NAME_None; };
			Policy.End = [](const FDreamSkillActionHandle&, bool) {};
			auto* Backend = UDreamSkillProjectBackend::Create(*Host, Set->Backend, MoveTemp(Policy));
			ON_SCOPE_EXIT { Router->Shutdown(); Host->Unequip(); };
			Driver->CanTarget = [Target](FName, AActor& Candidate) { return &Candidate == Target; };
			Driver->ApplyEffect = [Target](const FDreamSkillImpact& Value) { return Value.Target.Get() == Target; };
			if (!Host->Equip(Set, Backend, Error) || !Driver->Bind(Host, Router) || !Router->Start(Host, Set, Tree, Error))
			{
				Test->AddError(TEXT("Cannot start PIE route host: ") + Error);
				return true;
			}
			Host->ReadDebugResources = [](TMap<FName, float>& Out) { Out.Add(TEXT("Focus"), 42.f); };
			auto Capture = MakeShared<FLiveCapture>();
			if (!Test->TestTrue(TEXT("Select active authority"), FLiveCapture::Choices().Contains(TWeakObjectPtr<UDreamSkillComponent>(Host))
				&& Capture->Attach(Host))) { return true; }
			Test->TestTrue(TEXT("Resource provider"), Capture->Readout().Contains(TEXT("Focus 42")));
			Test->TestTrue(TEXT("Real press buffered 80ms before link"), Router->Push(TEXT("IA_Step"), 0)
				&& Router->Step(0) && Router->Push(TEXT("IA_Step"), 120) && Router->Step(120));
			Capture->Poll();
			const auto Early = Capture->Json();
			Test->TestTrue(TEXT("Window and native leaf observed"), Early.Contains(TEXT("opens in 80ms"))
				&& Early.Contains(TEXT("Observe_Step_Lean")) && Early.Contains(TEXT("Input.Step")));
			Test->TestTrue(TEXT("Real contact confirmed on target"), Driver->Stats().Confirmed == 1 && Early.Contains(Target->GetName()));
			Test->TestTrue(TEXT("Buffered transition and completion"), Router->Step(200)
				&& Router->State() == TEXT("Step.Pivot") && Router->Step(550) && Router->State() == TEXT("Idle"));
			TArray<FDreamSkillSimFrame> Frames;
			Test->TestTrue(TEXT("Replay captured inputs through existing simulator"), RunInputs(Document, Capture->Replay(), Frames, Error)
				&& Frames.Num() == 4 && Frames[2].State == TEXT("Step.Pivot") && Frames.Last().State == Router->State());
			bDeny = true;
			Test->TestTrue(TEXT("Backend rejects a routed cast"), Router->Push(TEXT("IA_Step"), 560) && Router->Step(560)
				&& Capture->Json().Contains(TEXT("Cost")) && Capture->Json().Contains(TEXT("RejectedStopped")));
			Capture->Freeze(true);
			const auto Frozen = Capture->Json();
			Host->Request(TEXT("Unknown"));
			Capture->Poll();
			Test->TestTrue(TEXT("Frozen event and snapshot values stable"), Frozen == Capture->Json());
			Capture->Freeze(false);
			Host->Request(TEXT("Unknown"));
			Test->TestTrue(TEXT("Direct request refusal visible"), Capture->Json().Contains(TEXT("UnknownSlot")));
			FString File, Saved;
			const bool bWritten = Capture->Export(File);
			TSharedPtr<FJsonObject> Report;
			Test->TestTrue(TEXT("Exported trace can be read back with its input and refusal"),
				bWritten && FFileHelper::LoadFileToString(Saved, *File)
				&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Saved), Report) && Report.IsValid()
				&& Report->GetStringField(TEXT("inputScript")) == Capture->Replay()
				&& Saved.Contains(TEXT("UnknownSlot")) && Saved.Contains(TEXT("opens in 80ms")));
			if (bWritten) { Test->AddInfo(TEXT("PIE capture: ") + File); }
			for (int32 I = 0; I < 520; ++I) { Host->Request(TEXT("Unknown")); }
			Test->TestTrue(TEXT("Bounded history"), Capture->History().Num() <= 512 && Capture->History().Num() >= 480);
			Capture->Detach();
			const auto Last = Capture->Serial();
			Host->Request(TEXT("Unknown"));
			Test->TestTrue(TEXT("Explicit detach stops callbacks and retains history"), Last == Capture->Serial() && !Capture->History().IsEmpty());
			return true;
		}
	private:
		FAutomationTestBase* Test;
		double Deadline = FPlatformTime::Seconds() + 30;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiveDebuggerPIE, "DreamSkillPIE.LiveDebugger",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FLiveDebuggerPIE::RunTest(const FString& Parameters)
	{
		if (!GEditor || GEditor->PlayWorld || !FParse::Param(FCommandLine::Get(), TEXT("DreamSkillPIE")))
		{
			AddInfo(TEXT("Opt in using -DreamSkillPIE in an idle test editor."));
			return true;
		}
		ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
		ADD_LATENT_AUTOMATION_COMMAND(FInspectPlayingHost(this));
		ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
		return true;
	}
}
#endif
