// Copyright DreamMoon. All Rights Reserved.

#include "DskPoseLayers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimSequence.h"
#include "AssetCompilingManager.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

namespace UE::DreamSkill::Editor
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskPoseLayerClockTest, "DreamSkill.Editor.PoseLayers.Clock",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskPoseLayerClockTest::RunTest(const FString& Parameters)
	{
		FDreamSkillAnimLayer Layer;
		Layer.EndMs = 1200;
		Layer.Sync = EDreamSkillSync::Master;
		TestEqual(TEXT("Master fits action"), PoseLayerPhase(Layer, 600, 0.25f), 0.5f);
		Layer.bLoop = true;
		TestEqual(TEXT("Looping master traverses native cycles"), PoseLayerPhase(Layer, 625, 0.25f), 0.5f);
		Layer.bLoop = false;
		Layer.StartMs = 150;
		Layer.Sync = EDreamSkillSync::Normalized;
		TestEqual(TEXT("Before start"), PoseLayerPhase(Layer, 149, 2.f), -1.f);
		TestEqual(TEXT("Inclusive start"), PoseLayerPhase(Layer, 150, 2.f), 0.f);
		TestEqual(TEXT("Delayed normalized midpoint"), PoseLayerPhase(Layer, 675, 2.f), 0.5f);
		TestEqual(TEXT("Exclusive end"), PoseLayerPhase(Layer, 1200, 2.f), -1.f);
		Layer.StartMs = 200;
		Layer.Sync = EDreamSkillSync::Independent;
		TestEqual(TEXT("Independent native speed"), PoseLayerPhase(Layer, 325, 0.5f), 0.25f);
		TestEqual(TEXT("Independent rate scale"), PoseLayerPhase(Layer, 325, 0.5f, 2.f), 0.5f);
		TestEqual(TEXT("Native clip finished before action"), PoseLayerPhase(Layer, 700, 0.5f), -1.f);
		Layer.bLoop = true;
		TestEqual(TEXT("Independent wraps"), PoseLayerPhase(Layer, 825, 0.5f), 0.25f);
		TestEqual(TEXT("Invalid duration"), PoseLayerPhase(Layer, 825, 0.f), -1.f);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskPoseLayerBonesTest, "DreamSkill.Editor.PoseLayers.Mannequin",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskPoseLayerBonesTest::RunTest(const FString& Parameters)
	{
		const FString Root = TEXT("/Game/Characters/");
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
		{
			const FString Content = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
			if (!TestTrue(TEXT("Template content installed"), FPaths::DirectoryExists(Content))) { return false; }
			Mount = FPackageName::RegisterMountPoint(Root, Content);
			if (!TestTrue(TEXT("Temporary mount"), Mount.IsValid())) { return false; }
		}
		ON_SCOPE_EXIT { if (Mount) { FPackageName::UnRegisterMountPoint(Mount); } };
		auto* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
		auto Load = [&Root](const FString& Name)
		{
			const FString Path = Root + TEXT("Mannequins/Anims/") + Name + TEXT(".") + FPaths::GetCleanFilename(Name);
			return LoadObject<UAnimSequence>(nullptr, *Path);
		};
		auto* Idle = Load(TEXT("Unarmed/MM_Idle"));
		auto* Attack = Load(TEXT("Unarmed/Attack/MM_Attack_01"));
		auto* Look = Load(TEXT("Rifle/AIM/MM_Rifle_Idle_ADS_AO_CU"));
		if (!TestTrue(TEXT("Manny, idle, attack and mesh-space additive look"), Mesh && Idle && Attack && Look
			&& Look->GetAdditiveAnimType() == AAT_RotationOffsetMeshSpace)) { return false; }
		UObject* Assets[] = { Mesh, Idle, Attack, Look };
		FAssetCompilingManager::Get().FinishCompilationForObjects(Assets);
		auto* Body = NewObject<UPoseableMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		Body->SetSkinnedAssetAndUpdate(Mesh);
		const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
		const int32 Right = Ref.FindBoneIndex(TEXT("upperarm_r"));
		const int32 Left = Ref.FindBoneIndex(TEXT("upperarm_l"));
		const int32 Neck = Ref.FindBoneIndex(TEXT("neck_01"));
		const int32 Head = Ref.FindBoneIndex(TEXT("head"));
		const int32 Leg = Ref.FindBoneIndex(TEXT("thigh_l"));
		if (!TestTrue(TEXT("Reference branches"), Right >= 0 && Left >= 0 && Neck >= 0 && Head >= 0 && Leg >= 0)) { return false; }

		auto Bind = [](UAnimSequence* Sequence, FName Mask, EDreamSkillSync Sync, int32 Start)
		{
			FDskPoseLayer Input;
			Input.Sequence = Sequence;
			Input.Layer.Mask = Mask;
			Input.Layer.StartMs = Start;
			Input.Layer.EndMs = 1200;
			Input.Layer.Sync = Sync;
			return Input;
		};
		TArray<FDskPoseLayer> Layers;
		Layers.Add(Bind(Idle, TEXT("All"), EDreamSkillSync::Independent, 0));
		Layers[0].Layer.bLoop = true;
		Layers.Add(Bind(Attack, TEXT("RightChain"), EDreamSkillSync::Master, 0));
		Layers.Add(Bind(Attack, TEXT("LeftChain"), EDreamSkillSync::Normalized, 150));
		Layers.Add(Bind(Look, TEXT("FaceOnly"), EDreamSkillSync::Independent, 200));
		Layers[3].Layer.bLoop = true;
		Layers[3].Layer.bAdditive = true;

		FString Error;
		auto Sample = [&](int32 Time, int32 Count)
		{
			if (SamplePoseLayers(*Body, Time, MakeArrayView(Layers.GetData(), Count), Error)) { return true; }
			AddError(Error);
			return false;
		};
		const auto& Pose = Body->BoneSpaceTransforms;
		if (!Sample(675, 1)) { return false; }
		const auto Base = Pose;
		if (!Sample(675, 2)) { return false; }
		TestTrue(TEXT("Right subtree changes only its arm"), !Pose[Right].Equals(Base[Right]) && Pose[Left].Equals(Base[Left]));
		const FTransform MasterArm = Pose[Right];
		if (!Sample(675, 3)) { return false; }
		TestTrue(TEXT("Delayed left layer preserves master"), !Pose[Left].Equals(Base[Left]) && Pose[Right].Equals(MasterArm));
		const auto Arms = Pose;
		if (!Sample(675, 4)) { return false; }
		TestTrue(TEXT("Additive neck branch is visible"), !Pose[Neck].Equals(Arms[Neck]) || !Pose[Head].Equals(Arms[Head]));
		TestTrue(TEXT("Preserve arms and base leg"), Pose[Right].Equals(MasterArm) && Pose[Left].Equals(Arms[Left])
			&& Pose[Leg].Equals(Base[Leg]));
		const auto Forward = Pose;
		if (!Sample(100, 4)) { return false; }
		const auto Rewound = Pose;
		if (!Sample(100, 2)) { return false; }
		TestTrue(TEXT("Rewind releases delayed layers"), Pose[Left].Equals(Rewound[Left]) && Pose[Neck].Equals(Rewound[Neck]));
		if (!Sample(675, 4)) { return false; }
		TestTrue(TEXT("Additive layer never accumulates across seeks"), Pose[Head].Equals(Forward[Head]) && Pose[Neck].Equals(Forward[Neck]));
		Layers[3].Root = TEXT("MissingPreviewBone");
		TestTrue(TEXT("Missing root drops only the bad layer"), !SamplePoseLayers(*Body, 675, Layers, Error)
			&& Error.Contains(TEXT("MissingPreviewBone")) && Pose[Neck].Equals(Arms[Neck]) && Pose[Left].Equals(Arms[Left]));
		Layers[3].Root = NAME_None;
		Layers[3].Sequence = Attack;
		TestTrue(TEXT("Never interpret an absolute pose as a delta"), !SamplePoseLayers(*Body, 675, Layers, Error)
			&& !Error.IsEmpty() && Pose[Neck].Equals(Arms[Neck]));
		Layers[2].Sequence = nullptr;
		Layers.SetNum(3);
		TestTrue(TEXT("Unbind removes stale arm"), !SamplePoseLayers(*Body, 675, Layers, Error) && Pose[Left].Equals(Base[Left]));
		if (!Sample(1200, 3)) { return false; }
		TestTrue(TEXT("Expired layers leave reference pose"), Pose[Right].Equals(Ref.GetRefBonePose()[Right]) && Error.IsEmpty());
		if (!Sample(675, 2) || !Sample(675, 0)) { return false; }
		TestTrue(TEXT("Clearing all bindings restores reference pose"), Pose[Right].Equals(Ref.GetRefBonePose()[Right]));
		TestTrue(TEXT("Unregistered component without a world"), !Body->IsRegistered() && !Body->GetWorld());
		return !HasAnyErrors();
	}
}
#endif
