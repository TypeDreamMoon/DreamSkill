// Copyright DreamMoon. All Rights Reserved.

#include "DskRigViewport.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskCameraPreview.h"
#include "DreamSkillCameraSampler.h"
#include "DreamSkillDefinition.h"
#include "AssetCompilingManager.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PreviewScene.h"

namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCameraRigActorFrames, "DreamSkill.Editor.Workspace.CameraRigActorFrames",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FCameraRigActorFrames::RunTest(const FString&)
	{
		const FString Root = TEXT("/Game/Characters/");
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
		{
			const FString Content = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
			if (!TestTrue(TEXT("Template characters installed"), FPaths::DirectoryExists(Content))) { return false; }
			Mount = FPackageName::RegisterMountPoint(Root, Content);
		}
		ON_SCOPE_EXIT { if (Mount) { FPackageName::UnRegisterMountPoint(Mount); } };
		auto* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
		if (!TestNotNull(TEXT("Manny mesh"), Mesh)) { return false; }
		UObject* Assets[] = { Mesh };
		FAssetCompilingManager::Get().FinishCompilationForObjects(Assets);

		FPreviewScene Scene(FPreviewScene::ConstructionValues().SetCreatePhysicsScene(false).SetTransactional(false));
		const FTransform Relative(FRotator(0, -90, 0), FVector(0, 0, -90));
		const FTransform Hero(FRotator(0, 76, 0), FVector(48, 72, 92));
		const FTransform Enemy(FRotator(0, -112, 0), FVector(-40, 290, 110));
		auto AddBody = [&](const FTransform& Owner)
		{
			auto* Body = NewObject<UPoseableMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			Body->SetSkinnedAssetAndUpdate(Mesh);
			Scene.AddComponent(Body, Relative * Owner);
			Body->RefreshBoneTransforms();
			return Body;
		};
		auto* Self = AddBody(Hero);
		auto* Partner = AddBody(Enemy);

		FDskCameraPreview Frames;
		Frames.SetMeshToActor(Relative);
		FDreamSkillAction Action;
		Action.Roles.Add(TEXT("Hero"), TEXT("Self"));
		Action.Roles.Add(TEXT("Focus"), TEXT("TargetOrSelf"));
		Action.Roles.Add(TEXT("Grip"), TEXT("Socket(Self, hand_r)"));
		auto& Rig = Action.CameraRig;
		Rig.bEnabled = true;
		Rig.Anchor = TEXT("Hero");
		Rig.LookAt = TEXT("Focus");
		Rig.Keys.AddDefaulted(2);
		Rig.Keys[0].Position = FVector(-130, 220, 87);
		Rig.Keys[1].Position = FVector(200, -110, 104);
		Rig.Keys[1].TimeMs = 1000;
		Rig.Keys[1].FOV = 37.f;
		FDskRigViewport Guide;
		Guide.Configure(Action, TEXT("role"));
		auto Check = [&](const TCHAR* Label, const FTransform& Anchor, const FTransform& Target, UPoseableMeshComponent* Other)
		{
			FMinimalViewInfo Expected;
			FTransform A, B;
			TestTrue(Label, FDreamSkillCameraSampler::Sample(Rig, 370, Anchor, &Target, Expected)
				&& Guide.Sample(Self, Other, 370, &Frames) && Guide.Basis(A, B)
				&& A.Equals(Anchor, .001) && B.Equals(Target, .001)
				&& Expected.Location.Equals(Guide.Lens.Location, .001)
				&& Expected.Rotation.Equals(Guide.Lens.Rotation, .001) && Expected.FOV == Guide.Lens.FOV);
		};
		Check(TEXT("Role-local rail and LookAt track separate actor frames"), Hero, Enemy, Partner);
		Check(TEXT("TargetOrSelf recovers to hero after opponent removal"), Hero, Hero, nullptr);
		if (!TestTrue(TEXT("Manny right hand available"), Self->DoesSocketExist(TEXT("hand_r")))) { return false; }
		Rig.Anchor = TEXT("Grip");
		Guide.Configure(Action, TEXT("socket"));
		Check(TEXT("A world-space hand socket is never capsule-compensated again"),
			Self->GetSocketTransform(TEXT("hand_r")), Enemy, Partner);
		return !HasAnyErrors();
	}
}
#endif
