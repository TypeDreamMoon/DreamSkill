// Copyright DreamMoon. All Rights Reserved.

#include "DskSpaceRenderProbeScene.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && DSK_WITH_REALM && DSK_WITH_STAGE
#include "DskHostTests.h"
#include "DskStarfallEffects.h"
#include "DreamRealmActorsSubsystem.h"
#include "DreamRealmSubsystem.h"
#include "DreamRealmViewSubsystem.h"
#include "DreamSkillComponent.h"
#include "DreamSkillPresentationComponent.h"
#include "Animation/AnimSequence.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/GameInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"

namespace UE::DreamSkill::Tests::RealmProbe
{
	// Keep only weak handles across EndPIE. The second cast intentionally remains visible at shutdown.
	struct FSession
	{
		TSharedRef<FDreamSkillSpaceBudget> Admission = MakeShared<FDreamSkillSpaceBudget>();
		TWeakObjectPtr<UDreamRealmSubsystem> Realms;
		TWeakObjectPtr<UDreamRealmActorsSubsystem> Actors;
		TWeakObjectPtr<UDreamRealmViewSubsystem> Views;
		TWeakObjectPtr<AActor> Winner;
		TWeakObjectPtr<UWorld> Scene;
		TWeakObjectPtr<UTextureRenderTarget2D> Output;
	};

	class FContend final : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test;
		TSharedRef<FSession> Session;
		FScenery Scenery;
		TWeakObjectPtr<UDreamSkillPresentationComponent> First, Second;
		TStrongObjectPtr<UDreamSkillSet> Set;
		TWeakObjectPtr<APlayerController> PC;
		FDreamSkillActionHandle Prior, Current;
		double Until = FPlatformTime::Seconds() + 80.;
		int32 Step = 0;

		bool Fail(const FString& Reason)
		{
			Test->AddError(Reason);
			return true;
		}

		UDreamSkillPresentationComponent* Create(UWorld& World, FString& Error)
		{
			auto* Avatar = World.SpawnActor<AActor>();
			if (!Avatar || !Scenery.Dress(*Avatar, Error)) { return nullptr; }
			auto* Host = NewObject<UDreamSkillComponent>(Avatar);
			Host->RegisterComponent();
			auto* Backend = NewObject<UDskAsyncTestBackend>(Host);
			Backend->Denial = TEXT("ObserverOnly");
			auto* Config = DuplicateObject<UDreamSkillSet>(Set.Get(), Avatar);
			Config->Backend = Backend->Kind();
			auto* Show = NewObject<UDreamSkillPresentationComponent>(Avatar);
			Show->RegisterComponent();
			if (!Host->Equip(Config, Backend, Error) || !Show->Bind(Host, Set.Get()) ||
				!Show->SetViewer(PC.Get(), EDreamSkillViewPolicy::Full)) { return nullptr; }
			Show->Actors.Add(TEXT("Hero"), Avatar);
			FDreamSkillSpaceBinding Input;
			Input.Budget = Session->Admission;
			Input.Mesh = Scenery.Body;
			Input.Weapon = Scenery.Weapon;
			Input.SourceToRealm = FTransform(-Ground);
			// This probe tests lifetime and arbitration. The standalone probe also checks visible pixels.
			Input.BuildScene = [State = Session](UWorld& Realm, AActor& Proxy)
			{
				State->Scene = &Realm;
				return Proxy.GetWorld() == &Realm;
			};
			Input.AcceptFrame = [](UTextureRenderTarget2D& Image, AActor& Proxy)
			{
				return Image.SizeX == 960 && Image.SizeY == 540 && Proxy.FindComponentByClass<UPoseableMeshComponent>()
					&& Proxy.FindComponentByClass<UStaticMeshComponent>() && !Proxy.GetWorld()->GetFirstPlayerController();
			};
			return Show->BindSpace(PC.Get(), TEXT("StarOcean"), Input) ? Show : nullptr;
		}

		bool Cast(UDreamSkillPresentationComponent& Show, FDreamSkillActionHandle& Handle)
		{
			const auto* Skill = Set->FindSkill(TEXT("Ultimate"));
			if (!Skill) { return false; }
			Handle = {FGuid::NewGuid(), FGuid::NewGuid(), Skill->Entry, 1, Skill->Version};
			FDreamSkillRequest Request;
			Request.Handle = Handle;
			Request.RequestId = Handle.ExecutionId;
			Request.Slot = TEXT("Ultimate");
			Request.Definition = MakeShared<FDreamSkillDefinition>(*Skill);
			Request.FrameRate = Set->FrameRate;
			Show.BeginAction(Request);
			Show.Sample(Handle, 350);
			return Show.SpaceStatus(PC.Get()).bShown;
		}

	public:
		FContend(FAutomationTestBase* In, TSharedRef<FSession> State) : Test(In), Session(State) {}
		bool Update() override
		{
			if (FPlatformTime::Seconds() >= Until) { return Fail(FString::Printf(TEXT("PIE timed out at step %d"), Step)); }
			UWorld* World = GEditor->PlayWorld;
			if (!World || !World->HasBegunPlay() || !World->GetFirstPlayerController()) { return false; }
			if (Step == 0)
			{
				PC = World->GetFirstPlayerController();
				auto* Game = World->GetGameInstance();
				Session->Realms = Game->GetSubsystem<UDreamRealmSubsystem>();
				Session->Actors = Game->GetSubsystem<UDreamRealmActorsSubsystem>();
				Session->Views = Game->GetSubsystem<UDreamRealmViewSubsystem>();
				if (!Session->Realms.IsValid() || !Session->Views.IsValid() || !Session->Actors.IsValid()) { return Fail(TEXT("Missing subsystems")); }
				FString Error;
				Set.Reset(Starfall::LoadWireSet(Error));
				if (!Set || !Scenery.Load(Error)) { return Fail(TEXT("PIE assets: ") + Error); }
				First = Create(*World, Error);
				Second = Create(*World, Error);
				if (!First.IsValid() || !Second.IsValid()) { return Fail(TEXT("PIE binding: ") + Error); }
				// No ticks between request and deadline. A late completion must never display.
				FDreamSkillActionHandle Missed;
				if (Cast(*First.Get(), Missed) || !First->SpaceStatus(PC.Get()).bFallback ||
					!First->SpaceStatus(PC.Get()).bReleased) { return Fail(TEXT("Unprepared cast did not fall back")); }
				First->EndAction(Missed, false);
				const auto Denied = Session->Admission->Snapshot();
				if (Denied.UsedBytes || Denied.Active || Denied.TimedOut != 1) { return Fail(TEXT("Late warmup retained a budget reservation")); }
				++Step;
				return false;
			}
			if (!First.IsValid() || !Second.IsValid() || !PC.IsValid()) { return Fail(TEXT("Lost PIE actors")); }
			if (Step == 1)
			{
				const auto State = Session->Realms->GetStats();
				if (State.Active || State.Pending || Session->Actors->NumActors() || Session->Views->NumViews()) { return false; }
				if (!First->PrewarmSpace(PC.Get(), TEXT("Ultimate"), TEXT("Cast"))) { return Fail(TEXT("Recast failed")); }
				++Step;
				return false;
			}
			if (Step == 2 || Step == 3)
			{
				auto* Show = Step == 2 ? First.Get() : Second.Get();
				const auto Status = Show->SpaceStatus(PC.Get());
				if (Status.bFallback) { return Fail(TEXT("Warm failed: ") + Status.Reason); }
				if (!Status.bReady) { return false; }
				if (!Cast(*Show, Step == 2 ? Prior : Current)) { return Fail(TEXT("Takeover failed: ") + Show->LastError() + Show->SpaceStatus(PC.Get()).Reason); }
				if (Step == 2 && !Second->PrewarmSpace(PC.Get(), TEXT("Ultimate"), TEXT("Cast"))) { return Fail(TEXT("Second prewarm failed")); }
				if (Step == 2 && Session->Admission->Snapshot().UsedBytes != 2ll * 960 * 540 * 4)
				{
					return Fail(TEXT("Active cast and prewarm must both be charged"));
				}
				++Step;
				return false;
			}
			First->Sample(Prior, 1200);
			First->EndAction(Prior, false);
			Second->Sample(Current, 1200);
			const auto State = Session->Realms->GetStats();
			const auto Budget = Session->Admission->Snapshot();
			if (Budget.Active != 1 || Budget.UsedBytes != 960 * 540 * 4 || Budget.PeakBytes != 2ll * Budget.UsedBytes)
			{
				return Fail(TEXT("Stale end affected the new budget winner"));
			}
			Session->Winner = Second->GetOwner();
			Session->Output = Second->SpaceOutput(PC.Get());
			if (State.Active != 1 || State.Pending || Session->Views->NumViews() != 1 || Session->Actors->NumActors() != 1 ||
				!Session->Scene.IsValid() || !Session->Output.IsValid() || !Second->SpaceStatus(PC.Get()).bShown || First->SpaceOutput(PC.Get()))
			{
				return Fail(TEXT("Stale cast affected the winning camera or retained a lease"));
			}
			Test->AddInfo(TEXT("SPACEPIE missed deadline released, recast shown, second actor won, stale end ignored, one live view before EndPIE"));
			return true;
		}
	};

	class FAfterEnd final : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test;
		TSharedRef<FSession> Session;
		double Until = FPlatformTime::Seconds() + 100.;
	public:
		FAfterEnd(FAutomationTestBase* In, TSharedRef<FSession> State) : Test(In), Session(State) {}
		bool Update() override
		{
			if (GEditor->PlayWorld && FPlatformTime::Seconds() < Until) { return false; }
			Test->TestFalse(TEXT("PIE has ended"), GEditor->PlayWorld != nullptr);
			const auto Budget = Session->Admission->Snapshot();
			Test->TestTrue(TEXT("No budget tickets after EndPIE"), !Budget.Active && !Budget.UsedBytes);
			Test->AddInfo(FString::Printf(TEXT("SPACEPIE reservedPeak=%lld live=%lld active=%d missed=%d"),
				Budget.PeakBytes, Budget.UsedBytes, Budget.Active, Budget.TimedOut));
			Test->TestFalse(TEXT("No retained world or visual objects"), Session->Winner.IsValid() || Session->Scene.IsValid() || Session->Output.IsValid());
			Test->TestFalse(TEXT("No surviving subsystem resources"),
				(Session->Views.IsValid() && (Session->Views->NumViews() || Session->Views->GetTargetBytes())) ||
				(Session->Actors.IsValid() && Session->Actors->NumActors()) ||
				(Session->Realms.IsValid() && (Session->Realms->GetStats().Active || Session->Realms->GetStats().Pending)));
			if (!Test->HasAnyErrors()) { Test->AddInfo(TEXT("SPACEPIE EndPIE released active scene, actor and texture")); }
			return true;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpacePIE, "DreamSkillRealmPIE.ContentionAndShutdown",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSpacePIE::RunTest(const FString& Parameters)
	{
		if (!GEditor || GEditor->PlayWorld || GEditor->IsPlaySessionRequestQueued() ||
			!FParse::Param(FCommandLine::Get(), TEXT("DreamSkillRealmPIE")) || FString(FApp::GetProjectName()) != TEXT("DreamStageTestHost"))
		{
			AddInfo(TEXT("Opt in using -DreamSkillRealmPIE in an idle DreamStageTestHost."));
			return true;
		}
		auto State = MakeShared<FSession>();
		ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
		ADD_LATENT_AUTOMATION_COMMAND(FContend(this, State));
		ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
		ADD_LATENT_AUTOMATION_COMMAND(FAfterEnd(this, State));
		return true;
	}
}
#endif
