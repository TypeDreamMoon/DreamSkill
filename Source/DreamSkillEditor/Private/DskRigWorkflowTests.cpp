// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Framework/Application/SlateApplication.h"
#include "SDskPreview.h"
#include "SDskRigPanel.h"
#include "SDskTimeline.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "Sections/MovieSceneFloatSection.h"
#include "Misc/AutomationTest.h"

namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigWorkflow, "DreamSkill.Editor.CameraRig.SequenceWriteback",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FRigWorkflow::RunTest(const FString&)
	{
		if (!FSlateApplication::IsInitialized()) { AddError(TEXT("Slate required")); return false; }
		auto Panel = SNew(SDskWorkspace);
		if (!Panel->OpenCameraRig()) { AddError(Panel->Status); return false; }
		const FString Original = Panel->Document->Set().Fingerprint;
		TestTrue(TEXT("Complex camera rejects a reversible export and reports why"),
			!Panel->ExportRig({}, false) && Panel->RigReport.Contains(TEXT("LookAt")) && Panel->RigReport.Contains(TEXT("Orbit")) &&
			!Panel->RigSequence.IsValid() && !Panel->Document->Dirty());
		Panel->Visit(TEXT("Dolly.Cast"));
		Panel->JumpToRigKey(TEXT("Approach"), 1000);
		if (!TestTrue(TEXT("Manual motion is editable in Sequencer"), Panel->ExportRig({}, false)))
		{
			AddError(Panel->Status);
			return false;
		}
		auto* Sequence = CastChecked<ULevelSequence>(Panel->RigSequence.Get());
		UMovieSceneFloatSection* Fov = nullptr;
		const UMovieScene* Scene = Sequence->GetMovieScene();
		for (const auto& Binding : Scene->GetBindings())
		{
			for (auto* Track : Binding.GetTracks())
			{
				if (const auto* Property = Cast<UMovieSceneFloatTrack>(Track);
					Property && Property->GetPropertyName() == TEXT("FieldOfView") && !Track->GetAllSections().IsEmpty())
				{
					Fov = Cast<UMovieSceneFloatSection>(Track->GetAllSections()[0]);
				}
			}
		}
		if (!TestTrue(TEXT("Real five-key lens channel"), Fov && Fov->GetChannel().GetData().GetValues().Num() == 5)) { return false; }
		Fov->GetChannel().GetData().GetValues()[1].Value = 61.f;
		if (!Panel->ImportRig()) { AddError(Panel->Status); return false; }
		auto& Doc = *Panel->Document;
		const auto* Action = Doc.FindAction(Panel->Selected);
		FMinimalViewInfo Lens;
		int32 At = INDEX_NONE;
		TestTrue(TEXT("Native channel edit reaches source, compiled definition and camera"),
			Action && Action->CameraRig.Keys[1].FOV == 61.f && Doc.Dirty() && Doc.Text().Contains(TEXT("61")) &&
			Panel->Preview->RigFrame(Lens, At) && At == 1000 && FMath::IsNearlyEqual(Lens.FOV, 61.f));
		const auto After = Doc.Set().Fingerprint;
		TestTrue(TEXT("Old asset cannot silently overwrite a new draft"), After != Original &&
			!Panel->ImportRig() && Doc.Set().Fingerprint == After);
		if (!TestTrue(TEXT("Entire import is one undo"), Doc.Undo() && !Doc.Dirty() && Doc.Set().Fingerprint == Original)) { return false; }
		Panel->Refresh();
		const auto* Before = Doc.FindAction(Panel->Selected);
		if (!Before) { return false; }
		const auto NewPosition = Before->CameraRig.Keys[1].Position + FVector(30., 0., 15.);
		Panel->Preview->OnRigMove(TEXT("Approach"), NewPosition);
		const auto* Moved = Doc.FindAction(Panel->Selected);
		TestTrue(TEXT("Viewport drag gesture writes a single draft change and keeps selection"),
			Moved && Moved->CameraRig.Keys[1].Position.Equals(NewPosition) &&
			Panel->Preview->RigKey() == TEXT("Approach") && Doc.Undo() && !Doc.Dirty());
		return !HasAnyErrors();
	}
}
#endif
