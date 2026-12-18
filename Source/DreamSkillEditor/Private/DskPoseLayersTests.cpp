// Copyright DreamMoon. All Rights Reserved.

#include "DskPoseLayers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetCompilingManager.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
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

	struct FDskPoseTestContent
	{
		const FString Root = TEXT("/Game/Characters/");
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;

		~FDskPoseTestContent()
		{
			if (Mount) { FPackageName::UnRegisterMountPoint(Mount); }
		}

		USkeletalMesh* LoadMesh()
		{
			if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
			{
				const FString Content = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
				if (!FPaths::DirectoryExists(Content)) { return nullptr; }
				Mount = FPackageName::RegisterMountPoint(Root, Content);
				if (!Mount) { return nullptr; }
			}
			return LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
		}

		UAnimSequence* Load(const FString& Name) const
		{
			const FString Path = Root + TEXT("Mannequins/Anims/") + Name + TEXT(".") + FPaths::GetCleanFilename(Name);
			return LoadObject<UAnimSequence>(nullptr, *Path);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskPoseLayerBonesTest, "DreamSkill.Editor.PoseLayers.Mannequin",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskPoseLayerBonesTest::RunTest(const FString& Parameters)
	{
		FDskPoseTestContent Content;
		auto* Mesh = Content.LoadMesh();
		auto* Idle = Content.Load(TEXT("Unarmed/MM_Idle"));
		auto* Attack = Content.Load(TEXT("Unarmed/Attack/MM_Attack_01"));
		auto* Look = Content.Load(TEXT("Rifle/AIM/MM_Rifle_Idle_ADS_AO_CU"));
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

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskPoseMontageTest, "DreamSkill.Editor.PoseLayers.Montage",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskPoseMontageTest::RunTest(const FString& Parameters)
	{
		FDskPoseTestContent Content;
		auto* Mesh = Content.LoadMesh();
		auto* Idle = Content.Load(TEXT("Unarmed/MM_Idle"));
		auto* Attack = Content.Load(TEXT("Unarmed/Attack/MM_Attack_01"));
		if (!TestTrue(TEXT("Manny and two source clips"), Mesh && Idle && Attack && Idle->GetPlayLength() > 0.75f
			&& Idle->RateScale == 1.f && Attack->RateScale == 1.f)) { return false; }
		UObject* Assets[] = { Mesh, Idle, Attack };
		FAssetCompilingManager::Get().FinishCompilationForObjects(Assets);
		auto* Body = NewObject<UPoseableMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		Body->SetSkinnedAssetAndUpdate(Mesh);
		FDskPoseLayer Input;
		Input.Layer.Channel = TEXT("Body");
		Input.Layer.Slot = FAnimSlotGroup::DefaultSlotName;
		Input.Layer.Sync = EDreamSkillSync::Master;
		Input.Layer.EndMs = 1000;
		auto* Montage = UAnimMontage::CreateSlotAnimationAsDynamicMontage(Attack, Input.Layer.Slot);
		if (!TestNotNull(TEXT("Transient attack montage"), Montage)) { return false; }
		Input.Montage = Montage;

		// Keep the original track length. Idle brackets a section containing two
		// reversed repetitions of the middle half of Attack, at double speed.
		const float Length = Montage->GetPlayLength();
		auto& Segments = Montage->SlotAnimTracks[0].AnimTrack.AnimSegments;
		FAnimSegment Strike = Segments[0];
		Strike.StartPos = Length * 0.25f;
		Strike.AnimStartTime = Length * 0.25f;
		Strike.AnimEndTime = Length * 0.75f;
		Strike.AnimPlayRate = -2.f;
		Strike.LoopingCount = 2;
		FAnimSegment Rest;
		Rest.SetAnimReference(Idle, true);
		Rest.AnimEndTime = Length * 0.25f;
		Segments = { Rest, Strike, Rest };
		Segments[2].StartPos = Length * 0.75f;
		if (!TestEqual(TEXT("Add strike section"), Montage->AddAnimCompositeSection(TEXT("Strike"), Strike.StartPos), 1)
			|| !TestEqual(TEXT("Add recovery"), Montage->AddAnimCompositeSection(TEXT("Recover"), Segments[2].StartPos), 2)) { return false; }

		int32 Active = 0;
		FString Error;
		auto Sample = [&](const FDskPoseLayer& Source, int32 Ms)
		{
			return SamplePoseLayers(*Body, Ms, MakeArrayView(&Source, 1), Error, &Active);
		};
		auto Compare = [&](int32 Ms, UAnimSequence* Expected, int32 ExpectedMs, EDreamSkillSync Clock)
		{
			if (!Sample(Input, Ms) || Active != 1)
			{
				AddError(FString::Printf(TEXT("Montage at %d ms yielded %d layers. %s"), Ms, Active, *Error));
				return;
			}
			const auto Actual = Body->BoneSpaceTransforms;
			FDskPoseLayer Direct;
			Direct.Layer.EndMs = 1000;
			Direct.Layer.Sync = Clock;
			Direct.Sequence = Expected;
			if (!TestTrue(TEXT("Reference sequence"), Sample(Direct, ExpectedMs) && Active == 1)) { return; }
			for (int32 Index = 0; Index < Actual.Num(); ++Index)
			{
				if (!Actual[Index].Equals(Body->BoneSpaceTransforms[Index], 0.0001))
				{
					AddError(FString::Printf(TEXT("Bone %d at %d ms differs from %s at %d ms."), Index, Ms, *Expected->GetName(), ExpectedMs));
					return;
				}
			}
		};
		Input.Layer.Section = TEXT("Strike");
		Compare(0, Attack, 750, EDreamSkillSync::Master);
		Compare(625, Attack, 625, EDreamSkillSync::Master);
		Compare(125, Attack, 625, EDreamSkillSync::Master);
		Input.Layer.Section = NAME_None;
		Compare(750, Idle, 0, EDreamSkillSync::Independent);
		Compare(250, Attack, 750, EDreamSkillSync::Master);
		Input.Layer.Section = TEXT("MissingSection");
		TestTrue(TEXT("Missing section clears the layer"), !Sample(Input, 0) && Active == 0 && Error.Contains(TEXT("MissingSection")));
		Input.Layer.Section = TEXT("Strike");
		Input.Layer.Slot = TEXT("MissingSlot");
		TestTrue(TEXT("Never substitute an unrelated slot"), !Sample(Input, 0) && Active == 0 && Error.Contains(TEXT("MissingSlot")));
		Input.Layer.Slot = FAnimSlotGroup::DefaultSlotName;
		Input.Montage = nullptr;
		Input.Sequence = Attack;
		TestTrue(TEXT("Sequence cannot silently ignore a section"), !Sample(Input, 0) && Active == 0 && !Error.IsEmpty());

		auto* IdleMontage = UAnimMontage::CreateSlotAnimationAsDynamicMontage(Idle, Input.Layer.Slot);
		if (!TestNotNull(TEXT("Transient independent montage"), IdleMontage)) { return false; }
		IdleMontage->RateScale = 2.f;
		if (!TestEqual(TEXT("Start offset"), IdleMontage->AddAnimCompositeSection(TEXT("Middle"), 0.25f), 1)
			|| !TestEqual(TEXT("End offset"), IdleMontage->AddAnimCompositeSection(TEXT("End"), 0.75f), 2)) { return false; }
		Input.Montage = IdleMontage;
		Input.Sequence = nullptr;
		Input.Layer.Section = TEXT("Middle");
		Input.Layer.StartMs = 100;
		Input.Layer.Sync = EDreamSkillSync::Normalized;
		Compare(550, Idle, 500, EDreamSkillSync::Independent);
		Input.Layer.Sync = EDreamSkillSync::Independent;
		Compare(225, Idle, 500, EDreamSkillSync::Independent);
		TestTrue(TEXT("Independent section expired"), Sample(Input, 350) && Active == 0 && Error.IsEmpty());
		Input.Layer.bLoop = true;
		Compare(475, Idle, 500, EDreamSkillSync::Independent);
		TestTrue(TEXT("No world or player"), !Body->GetWorld() && !Body->IsRegistered());
		return !HasAnyErrors();
	}
}
#endif
