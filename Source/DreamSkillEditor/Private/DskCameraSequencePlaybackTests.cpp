// Copyright DreamMoon. All Rights Reserved.

#include "DskCameraSequence.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskWorkspace.h"
#include "DreamSkillCameraSampler.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Interfaces/IPluginManager.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "MovieScene.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Tests/AutomationCommon.h"

namespace UE::DreamSkill::Editor::CameraSequenceTests
{
	bool VerifyPlayback(FAutomationTestBase& Test, ULevelSequence* Sequence, const FDreamSkillCameraRig& Rig, const FTransform& Anchor)
	{
		auto* CutTrack = Sequence->GetMovieScene()->GetCameraCutTrack();
		auto* Cut = CutTrack && CutTrack->GetAllSections().Num() == 1
			? Cast<UMovieSceneCameraCutSection>(CutTrack->GetAllSections()[0]) : nullptr;
		if (!Test.TestNotNull(TEXT("Find authored camera cut"), Cut)) { return false; }
		FTestWorldWrapper Game;
		if (!Game.CreateTestWorld(EWorldType::Game) || !Game.BeginPlayInTestWorld())
		{
			Game.ForwardErrorMessages(&Test);
			return false;
		}
		UWorld* World = Game.GetTestWorld();
		auto* Viewer = World->SpawnActor<APlayerController>();
		if (!Viewer || !Viewer->PlayerCameraManager) { Test.AddError(TEXT("No isolated camera manager.")); return false; }
		Viewer->SetAsLocalPlayerController();
		Viewer->Player = NewObject<ULocalPlayer>(GEngine);
		ON_SCOPE_EXIT { Viewer->Player = nullptr; };
		ALevelSequenceActor* Host = nullptr;
		auto* Player = ULevelSequencePlayer::CreateLevelSequencePlayer(World, Sequence, FMovieSceneSequencePlaybackSettings(), Host);
		if (!Test.TestTrue(TEXT("Create isolated sequence player"), Player && Host)) { return false; }
		// The camera-cut game handler selects the playback actor's owner. No editor viewport participates.
		Host->SetOwner(Viewer);
		Player->Play();
		ON_SCOPE_EXIT { Player->Stop(); };
		for (int32 Ms : {500, 1000, 1500, 2000, 2750, 3250})
		{
			Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(float(Ms) / 1000.f, EUpdatePositionMethod::Jump));
			const auto Objects = Player->GetBoundObjects(Cut->GetCameraBindingID());
			auto* Actor = Objects.Num() == 1 ? Cast<ACineCameraActor>(Objects[0]) : nullptr;
			if (!Test.TestNotNull(TEXT("Cut binding resolves to one spawned CineCamera"), Actor)) { return false; }
			auto* Lens = Actor->GetCineCameraComponent();
			Test.TestTrue(TEXT("Cut drives this world's actual player camera"),
				Viewer->GetViewTarget() == Actor && Player->GetActiveCameraComponent() == Lens);
			FMinimalViewInfo Expected, Frame;
			if (!FDreamSkillCameraSampler::Sample(Rig, Ms, Anchor, &Anchor, Expected)) { Test.AddError(TEXT("Missing rig sample.")); return false; }
			Lens->GetCameraView(0.f, Frame);
			const float Focal = 18.f / FMath::Tan(FMath::DegreesToRadians(Expected.FOV * .5f));
			const float Focus = Expected.PostProcessSettings.DepthOfFieldFocalDistance;
			const float Aperture = Expected.PostProcessSettings.DepthOfFieldFstop;
			Test.AddInfo(FString::Printf(TEXT("%d ms, actual / expected FOV %.3f / %.3f, focal mm %.3f / %.3f, focus cm %.3f / %.3f, aperture %.3f / %.3f"),
				Ms, Frame.FOV, Expected.FOV, Lens->CurrentFocalLength, Focal, Lens->FocusSettings.ManualFocusDistance, Focus,
				Lens->CurrentAperture, Aperture));
			Test.TestTrue(TEXT("CineCamera matches the source position and rotation"),
				Frame.Location.Equals(Expected.Location, .01) && Frame.Rotation.Equals(Expected.Rotation, .01));
			Test.TestTrue(TEXT("FOV drives physical focal length, focus and aperture are animated"),
				FMath::IsNearlyEqual(Frame.FOV, Expected.FOV, .01f) && FMath::IsNearlyEqual(Lens->CurrentFocalLength, Focal, .01f)
				&& FMath::IsNearlyEqual(Lens->FocusSettings.ManualFocusDistance, Focus, .01f)
				&& FMath::IsNearlyEqual(Lens->CurrentAperture, Aperture, .01f));
		}
		return !Test.HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiveCamera, "DreamSkill.Editor.CameraSequence.Playback",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FLiveCamera::RunTest(const FString&)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		FWorkspace Doc;
		FString Report;
		if (!TestTrue(TEXT("Open Dolly for playback"), Plugin && Doc.Open(Plugin->GetBaseDir() /
			TEXT("Examples/CameraRig/CameraRig.dsks"), Report) && Doc.Valid() && Doc.FindAction(TEXT("Dolly.Cast")))) { return false; }
		const auto& Action = *Doc.FindAction(TEXT("Dolly.Cast"));
		ULevelSequence* Sequence = nullptr;
		if (!ExportCameraSequence(Action, Doc.Set().Fingerprint, {}, false, FTransform::Identity, nullptr, Sequence, Report))
		{
			AddError(Report);
			return false;
		}
		return VerifyPlayback(*this, Sequence, Action.CameraRig, FTransform::Identity);
	}
}
#endif
