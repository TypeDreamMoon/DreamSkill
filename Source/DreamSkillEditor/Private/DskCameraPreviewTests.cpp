// Copyright DreamMoon. All Rights Reserved.

#include "DskCameraPreview.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskWorkspace.h"
#include "Components/PoseableMeshComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Editor
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskCameraPreviewTest, "DreamSkill.Editor.Workspace.CameraPreview",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskCameraPreviewTest::RunTest(const FString& Parameters)
	{
		FDskCameraPreview Camera;
		FMinimalViewInfo Base, View;
		Base.Location = FVector(-500, 20, 100);
		Base.FOV = 48.f;
		auto* Body = NewObject<UPoseableMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		const FTransform Origin(FRotator(0, 90, 0), FVector(30, 60, 5));
		Body->SetWorldTransform(Origin);
		auto Sample = [&](int32 Ms) { return Camera.Sample(Body, Ms, Base, View); };
		TestTrue(TEXT("Empty document preserves free camera"), !Sample(0) && View.Location.Equals(Base.Location) && View.FOV == Base.FOV);
#if DSK_WITH_STAGE
		// Compile a standalone camera with an inlined dolly at the same time as the second cut.
		// No project files, player, viewport, level or spawned actor are involved.
		const FString StageText = TEXT(R"STAGE(stage Frost
  duration 2.5s
  shots
    Gather local (250, 80, 140) of Hero look Hero fov 38
    Burst local (50, -650, 390) of Focus look Hero fov 58
  camera
    0.0s blend from game 0.2s
    0.8s cut -> Gather hard
    1.6s cut -> Burst hard
  restore
    camera blend back 0.4s
)STAGE");
		const FString Skill = TEXT(R"DSK(Skill Frost {
    Entry = Cast
    Ability = GA_Test
    Action Cast {
        Duration = 2500ms
        Stage = "Frost.dstage"
        StageClock = Action
        Roles {
            Hero = Self
            Focus = TargetOrSelf
        }
        Timeline {
            camera
                1600ms push 30cm over 0.5s
                300ms shake CS_Example
        }
        Transitions { Finish -> End on Completed }
    }
})DSK");
		Compiler::FCompiledSet Set;
		TArray<Compiler::FIssue> Issues;
		const bool bCompiled = Compiler::CompileDraft(FPaths::ProjectDir() / TEXT("Pack.dsks"), [&](const FString& Path, FString& Text)
		{
			const FString File = FPaths::GetCleanFilename(Path);
			if (File == TEXT("Pack.dsks")) { Text = TEXT("SkillSet Pack {\n Backend = GAS\n Skills { Ultimate = Frost }\n}"); }
			else if (File == TEXT("Frost.dsk")) { Text = Skill; }
			else if (File == TEXT("Frost.dstage")) { Text = StageText; }
			else { return false; }
			return true;
		}, Set, Issues);
		for (const auto& Issue : Issues) { AddError(Issue.Diagnostic.Code + TEXT(" ") + Issue.Diagnostic.Message); }
		if (!TestTrue(TEXT("Compile a mixed camera track"), bCompiled)) { return false; }
		const auto* Action = Set.Slots.FindChecked(TEXT("Ultimate")).FindAction(TEXT("Cast"));
		if (!TestTrue(TEXT("Two inline clips"), Action && Action->Clips.Num() == 2)) { return false; }
		Camera.Load(Set, TEXT("Ultimate.Cast"), Action);
		const auto& Events = Camera.Markers();
		if (!TestTrue(TEXT("Camera track with restore and cue"), Camera.HasCamera() && Events.Num() == 6)) { return false; }
		TestTrue(TEXT("Cue is a marker only"), Events[1].bCue && Events[1].StartMs == 300 && Events[1].SourceFile == TEXT("Frost.dsk"));
		TestTrue(TEXT("External shot source"), Events[2].SourceFile == TEXT("Frost.dstage") && Events[2].SourceLine == 8
			&& Events[2].Label.Contains(TEXT("Gather")) && !Events[2].ClipId.IsValid());
		TestTrue(TEXT("Inline push source and span"), Events[4].ClipId == Action->Clips[0].StableId && Events[4].SourceLine == 14
			&& Events[4].StartMs == 1600 && Events[4].EndMs == 2100);
		TestTrue(TEXT("Restore extends beyond the action"), Events.Last().bRestore && Events.Last().StartMs == 2500 && Events.Last().EndMs == 2900);

		TestTrue(TEXT("Initial view retained until cut"), Sample(799) && View.Location.Equals(Base.Location) && View.FOV == Base.FOV);
		TestTrue(TEXT("First shot uses subject transform"), Sample(800)
			&& View.Location.Equals(Origin.TransformPosition(FVector(250, 80, 140)), 0.001) && View.FOV == 38.f);
		const FMinimalViewInfo Gather = View;
		const FVector Burst = Origin.TransformPosition(FVector(50, -650, 390));
		TestTrue(TEXT("Second shot at exact boundary"), Sample(1600) && View.Location.Equals(Burst, 0.001) && View.FOV == 58.f);
		auto* Opponent = NewObject<UPoseableMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		const FTransform Other(FRotator(0, -90, 0), FVector(300, 160, 5));
		Opponent->SetWorldTransform(Other);
		TestTrue(TEXT("TargetOrSelf follows the selected opponent"), Camera.Sample(Body, 1600, Base, View, Opponent)
			&& View.Location.Equals(Other.TransformPosition(FVector(50, -650, 390)), 0.001) && View.FOV == 58.f);
		const FVector Forward = (Origin.GetLocation() - Burst).GetSafeNormal();
		TestTrue(TEXT("Half push at 1850"), Sample(1850) && View.Location.Equals(Burst + Forward * 15, 0.001));
		TestTrue(TEXT("Full push"), Sample(2100) && View.Location.Equals(Burst + Forward * 30, 0.001));
		TestTrue(TEXT("Halfway back to free camera"), Sample(2700) && FMath::IsNearlyEqual(View.FOV, 53.f, 0.001f));
		TestTrue(TEXT("Restore complete"), !Sample(2900) && View.Location.Equals(Base.Location) && View.FOV == Base.FOV);
		TestTrue(TEXT("Rewind across both cuts"), Sample(800) && View.Location.Equals(Gather.Location)
			&& View.Rotation.Equals(Gather.Rotation) && View.FOV == Gather.FOV);
		TestTrue(TEXT("Subject untouched"), !Body->GetWorld() && Body->GetComponentTransform().Equals(Origin));

		// An actor, its opponent and their meshes generally have four different coordinate frames.
		const FTransform SelfMesh(FRotator(0, -90, 0), FVector(0, 0, -90));
		const FTransform TargetMesh(FRotator(0, 30, 0), FVector(5, 2, -63));
		Body->SetWorldTransform(SelfMesh * Origin);
		Opponent->SetWorldTransform(TargetMesh * Other);
		Camera.SetMeshToActor(SelfMesh, TargetMesh);
		const FVector TargetShot = Other.TransformPosition(FVector(50, -650, 390));
		TestTrue(TEXT("Target shot and self LookAt use independent owners"),
			Camera.Sample(Body, 1600, Base, View, Opponent) && View.Location.Equals(TargetShot, .001)
			&& View.Rotation.Equals((Origin.GetLocation() - TargetShot).Rotation(), .001));
		TestTrue(TEXT("TargetOrSelf without a partner uses the owner's mesh frame"),
			Sample(1600) && View.Location.Equals(Burst, .001));
		Body->SetWorldTransform(SelfMesh * Other);
		TestTrue(TEXT("Rewinding after movement resolves the new live actor transform"),
			Sample(800) && View.Location.Equals(Other.TransformPosition(FVector(250, 80, 140)), .001));
		Camera.SetMeshToActor(FTransform(FQuat::Identity, FVector::ZeroVector, FVector(1, 0, 1)));
		TestTrue(TEXT("A singular frame cannot leave stale offsets"), Camera.ActorFrame(Body).Equals(Body->GetComponentTransform()));
		Camera.SetMeshToActor(SelfMesh);
		Camera.Load(Set, TEXT("Ultimate.Cast"), Action);
		TestTrue(TEXT("Reload preserves legacy unprofiled mesh placement"),
			Sample(800) && View.Location.Equals(Body->GetComponentTransform().TransformPosition(FVector(250, 80, 140)), .001));
#endif
		Camera.Configure(FWorkspace(), NAME_None);
		TestTrue(TEXT("Changing action discards stale shots"), !Camera.HasCamera() && Camera.Markers().IsEmpty() && !Sample(800));
		return !HasAnyErrors();
	}
}
#endif
