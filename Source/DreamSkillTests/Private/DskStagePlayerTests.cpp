// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillStagePlayer.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
#include "DreamStageAsset.h"
#include "DreamStageDirector.h"
#include "DreamStageWatchdog.h"
#include "Camera/CameraActor.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

namespace UE::DreamSkill::Tests::StagePlayer
{
	using ETrack = EDnaStageTrack;
	using EVerb = EDnaStageVerb;

	static FDnaStageEntry& Add(TArray<FDnaStageEntry>& Entries, ETrack Track, EVerb Verb)
	{
		FDnaStageEntry& Entry = Entries.AddDefaulted_GetRef();
		Entry.Track = Track;
		Entry.Verb = Verb;
		return Entry;
	}

	static FDnaStageData Performance(FName Name, float Share)
	{
		FDnaStageData Data;
		Data.Name = Name;
		Data.Duration = 2.5f;
		Add(Data.Entries, ETrack::Camera, EVerb::BlendFromGame);
		Add(Data.Entries, ETrack::Light, EVerb::RampDark).Amount = Share;
		Add(Data.Entries, ETrack::Ui, EVerb::HideHud);
		Add(Data.Restore, ETrack::Light, EVerb::RestoreLight).Over = 0.3f;
		Add(Data.Restore, ETrack::Camera, EVerb::BlendBack).Over = 0.4f;
		Add(Data.Restore, ETrack::Ui, EVerb::ShowHud);
		return Data;
	}

	struct FFixture
	{
		FTestWorldWrapper Game;
		APlayerController* Controller = nullptr;
		AHUD* Hud = nullptr;
		AActor* OriginalView = nullptr;
		UDirectionalLightComponent* Sun = nullptr;
		UDreamStageWatchdog* Watchdog = nullptr;
		UDreamStageAsset* Asset = nullptr;
		FDreamSkillActionHandle Action{FGuid::NewGuid(), FGuid::NewGuid(), TEXT("Cast"), 1, 1};
		FDreamSkillStagePlayer Player;
		FString Error;

		~FFixture()
		{
			Player.Reset();
			if (IsValid(Controller)) { Controller->Player = nullptr; }
		}

		bool Open(FAutomationTestBase& Test)
		{
			if (!Game.CreateTestWorld(EWorldType::Game) || !Game.BeginPlayInTestWorld())
			{
				Game.ForwardErrorMessages(&Test);
				return false;
			}
			UWorld* World = Game.GetTestWorld();
			Watchdog = World->GetSubsystem<UDreamStageWatchdog>();
			Controller = World->SpawnActor<APlayerController>();
			OriginalView = World->SpawnActor<AActor>();
			if (!Test.TestTrue(TEXT("World services"), Watchdog && Controller && OriginalView)) { return false; }
			Controller->SetAsLocalPlayerController();
			Controller->Player = NewObject<ULocalPlayer>(GEngine, NAME_None, RF_Transient);
			Controller->SpawnDefaultHUD();
			Hud = Controller->GetHUD();
			if (!Test.TestNotNull(TEXT("Native player HUD"), Hud)) { return false; }
			Hud->bShowHUD = true;
			Sun = NewObject<UDirectionalLightComponent>(OriginalView);
			Sun->SetMobility(EComponentMobility::Movable);
			OriginalView->SetRootComponent(Sun);
			Sun->SetIntensity(8.f);
			Sun->RegisterComponent();
			Controller->SetViewTarget(OriginalView);
			Asset = NewObject<UDreamStageAsset>();
			Asset->SetStage(Performance(TEXT("Skill"), 0.5f));
			return Test.TestTrue(TEXT("Initial view and sunlight"), Restored());
		}

		bool Start(FAutomationTestBase& Test)
		{
			TMap<FName, AActor*> Roles;
			Roles.Add(TEXT("Focus"), OriginalView);
			const bool bStarted = Player.Start(Controller, Action, Asset, Roles, Error);
			return Test.TestTrue(TEXT("Start skill stage: ") + Error, bStarted && Player.IsPlaying());
		}

		bool Restored(bool bWasShown = true) const
		{
			return !Player.IsPlaying() && Watchdog->GetPlaying().IsEmpty() && Sun->Intensity == 8.f
				&& Hud->bShowHUD == bWasShown && Controller->GetViewTarget() == OriginalView;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskStageTail, "DreamSkill.Presentation.Stage.RestoreTail",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskStageTail::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		FDnaStageData Data = F.Asset->GetStage();
		Add(Data.Entries, ETrack::Game, EVerb::TimeScale).Amount = 0.25f;
		Add(Data.Entries, ETrack::Game, EVerb::InputLock);
		Add(Data.Restore, ETrack::Game, EVerb::DamageWindow);
		F.Asset->SetStage(Data);
		if (!F.Start(*this)) { return false; }
		auto* Director = Cast<UDreamStageDirector>(F.Player.Director());
		if (!TestNotNull(TEXT("Native director"), Director)) { return false; }
		TestTrue(TEXT("Manual clock and role"), Director->bManualAdvance && Director->ResolveActor(TEXT("Focus")) == F.OriginalView);
		TWeakObjectPtr<ACameraActor> Camera = Cast<ACameraActor>(F.Controller->GetViewTarget());
		TestTrue(TEXT("Stage owns view, light and HUD at zero"), Camera.IsValid() && F.Sun->Intensity == 4.f && !F.Hud->bShowHUD);
		TestTrue(TEXT("Gameplay stays outside the director"), Director->GetPose().TimeDilation == 1.f && !Director->GetPose().bInputLocked);
		TestTrue(TEXT("Absolute action time"), F.Player.Advance(F.Action, 800) && F.Player.Advance(F.Action, 1600));
		TestFalse(TEXT("Duplicate"), F.Player.Advance(F.Action, 1600));
		TestFalse(TEXT("Rewind"), F.Player.Advance(F.Action, 800));
		TestFalse(TEXT("Past action end"), F.Player.Advance(F.Action, 2501));
		F.Player.AdvanceTail(1.f);
		TestEqual(TEXT("Only the action moved the clock"), Director->GetSeconds(), 1.6f);
		TestTrue(TEXT("Finish reaches the restore block"), F.Player.Finish(F.Action) && F.Player.IsRestoring()
			&& Director->GetSeconds() == 2.5f && F.Hud->bShowHUD && !Director->GetPose().bDamageWindow);
		TestFalse(TEXT("Action no longer owns the clock"), F.Player.Advance(F.Action, 2000));
		F.Player.AdvanceTail(0.15f);
		TestEqual(TEXT("Halfway through light restore"), F.Sun->Intensity, 6.f, 0.001f);
		F.Player.AdvanceTail(0.16f);
		TestTrue(TEXT("Camera tail outlives light"), F.Player.IsRestoring() && Camera.IsValid() && F.Sun->Intensity == 8.f);
		F.Player.AdvanceTail(0.09f);
		TestTrue(TEXT("Release after 400 ms"), F.Restored() && !Camera.IsValid() && !Director->ResolveActor(TEXT("Focus")));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskStageInterrupt, "DreamSkill.Presentation.Stage.Interrupt",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskStageInterrupt::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		TestFalse(TEXT("Missing asset"), F.Player.Start(F.Controller, F.Action, nullptr, {}, F.Error));
		TestTrue(TEXT("Failure leaves resources alone"), !F.Error.IsEmpty() && F.Restored());
		if (!F.Start(*this)) { return false; }
		TestTrue(TEXT("Skip immediately"), F.Player.Skip(F.Action) && F.Restored());
		TestFalse(TEXT("Skip once"), F.Player.Skip(F.Action));
		++F.Action.Generation;
		if (!F.Start(*this)) { return false; }
		TestTrue(TEXT("Enter tail"), F.Player.Finish(F.Action) && F.Player.IsRestoring());
		F.Player.AdvanceTail(0.1f);
		F.Player.Reset();
		TestTrue(TEXT("Cancel during restore"), F.Restored());
		F.Hud->bShowHUD = false;
		++F.Action.Generation;
		if (!F.Start(*this)) { return false; }
		UDreamStageDirector::InterruptAll(F.Controller, EDnaStageEnd::Death);
		TestTrue(TEXT("Death restores an already hidden HUD"), F.Restored(false));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskStageReplace, "DreamSkill.Presentation.Stage.Replacement",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskStageReplace::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this) || !F.Start(*this)) { return false; }
		const FDreamSkillActionHandle Old = F.Action;
		const uint32 First = F.Player.Number();
		auto* Director = Cast<UDreamStageDirector>(F.Player.Director());
		if (!TestNotNull(TEXT("Skill director"), Director)) { return false; }
		TestTrue(TEXT("First play is restoring"), F.Player.Finish(Old) && F.Player.IsRestoring());
		++F.Action.Generation;
		if (!TestTrue(TEXT("Re-enter the action"), F.Player.Start(F.Controller, F.Action, F.Asset, {}, F.Error))) { return false; }
		const uint32 Second = F.Player.Number();
		TestTrue(TEXT("New play, same director, no stale roles"), Second && Second != First && F.Player.Director() == Director
			&& !Director->ResolveActor(TEXT("Focus")) && !F.Player.IsRestoring());
		TestFalse(TEXT("Stale start"), F.Player.Start(F.Controller, Old, F.Asset, {}, F.Error));
		TestFalse(TEXT("Stale advance"), F.Player.Advance(Old, 800));
		TestFalse(TEXT("Stale finish"), F.Player.Finish(Old));
		TestFalse(TEXT("Stale skip"), F.Player.Skip(Old));
		F.Player.AdvanceTail(1.f);
		TestTrue(TEXT("Replacement starts at zero with a single claim"), Director->GetSeconds() == 0.f
			&& F.Player.Number() == Second && F.Sun->Intensity == 4.f && !F.Hud->bShowHUD);

		// Another caller can also replace the play without changing the action generation.
		const uint32 External = Director->Play(Performance(TEXT("External"), 0.25f));
		if (!TestTrue(TEXT("External play takes over"), External && External != Second && !F.Player.IsPlaying())) { return false; }
		TestFalse(TEXT("Action cannot drive the new play"), F.Player.Advance(F.Action, 1000));
		TestFalse(TEXT("Action cannot cancel the new play"), F.Player.Skip(F.Action));
		F.Player.Reset();
		if (!TestTrue(TEXT("Reset preserves the external director"), IsValid(Director) && Director->IsRegistered()
			&& Director->GetPlayNumber() == External && !Director->bManualAdvance)) { return false; }
		TestTrue(TEXT("External resources untouched"), Director->GetSeconds() == 0.f && F.Sun->Intensity == 2.f
			&& !F.Hud->bShowHUD && Cast<ACameraActor>(F.Controller->GetViewTarget()));
		TestTrue(TEXT("Only the new owner releases the view"), Director->StopPlay(External) && F.Restored());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskStageOverlap, "DreamSkill.Presentation.Stage.SharedResources",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskStageOverlap::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		// A separate director on the same actor stands in for a narrative adapter.
		auto* Story = UDreamStageDirector::FindOrAddStagePlayer(F.Controller);
		if (!TestNotNull(TEXT("Independent director"), Story)) { return false; }
		Story->bManualAdvance = true;
		for (bool bSkillEndsFirst : {true, false})
		{
			const uint32 StoryPlay = Story->Play(Performance(TEXT("Story"), 0.25f));
			AActor* StoryView = F.Controller->GetViewTarget();
			if (!TestTrue(TEXT("Story takes the view"), StoryPlay && Cast<ACameraActor>(StoryView))) { return false; }
			if (!F.Start(*this)) { return false; }
			AActor* SkillView = F.Controller->GetViewTarget();
			TestTrue(TEXT("Distinct simultaneous plays"), Story != F.Player.Director() && Story->GetPlayNumber() == StoryPlay
				&& F.Watchdog->GetPlaying().Num() == 2 && Cast<ACameraActor>(SkillView) && SkillView != StoryView);
			TestTrue(TEXT("Both dim the sun and hide HUD"), F.Sun->Intensity == 1.f && !F.Hud->bShowHUD);
			if (bSkillEndsFirst)
			{
				TestTrue(TEXT("Skill enters restore"), F.Player.Finish(F.Action));
				F.Player.AdvanceTail(0.4f);
				TestTrue(TEXT("Restore reveals the story view and keeps its claims"), Story->GetPlayNumber() == StoryPlay
					&& F.Controller->GetViewTarget() == StoryView && F.Sun->Intensity == 2.f && !F.Hud->bShowHUD);
				TestTrue(TEXT("Release story last"), Story->StopPlay(StoryPlay));
			}
			else
			{
				TestTrue(TEXT("Release story underneath skill"), Story->StopPlay(StoryPlay));
				TestTrue(TEXT("Skill retains view, light and HUD"), F.Player.IsPlaying()
					&& F.Controller->GetViewTarget() == SkillView && F.Sun->Intensity == 4.f && !F.Hud->bShowHUD);
				TestTrue(TEXT("Skip skill last"), F.Player.Skip(F.Action));
			}
			TestTrue(TEXT("Last owner restored original world"), F.Restored());
			++F.Action.Generation;
		}
		return !HasAnyErrors();
	}
}
#endif
