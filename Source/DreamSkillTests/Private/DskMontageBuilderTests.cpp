// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillMontageBuilder.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"

namespace UE::DreamSkill::MontageBuilderTests
{
	struct FFixture
	{
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		UAnimSequence* Idle = nullptr;
		USkeleton* Skeleton = nullptr;
		FDreamSkillAnimLayer Layer;

		bool Open(FAutomationTestBase& Test)
		{
			const FString Root = TEXT("/Game/Characters/");
			if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
			{
				const FString Content = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
				if (!Test.TestTrue(TEXT("UE template installed"), FPaths::FileExists(Content / TEXT("Mannequins/Anims/Unarmed/MM_Idle.uasset")))) { return false; }
				Mount = FPackageName::RegisterMountPoint(Root, Content);
				if (!Test.TestTrue(TEXT("Mount template characters"), Mount.IsValid())) { return false; }
			}
			Idle = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle"));
			if (!Test.TestTrue(TEXT("Template idle sequence"), Idle && Idle->GetSkeleton() && !Idle->HasRootMotion()
				&& !Idle->IsValidAdditive() && Idle->GetPlayLength() > 0.f)) { return false; }
			Skeleton = Idle->GetSkeleton();
			Layer.Channel = TEXT("Body");
			Layer.Slot = FAnimSlotGroup::DefaultSlotName;
			Layer.Source = Idle->GetName();
			Layer.Sync = EDreamSkillSync::Independent;
			Layer.EndMs = 1200;
			return Test.TestTrue(TEXT("DefaultSlot registered on skeleton"), Skeleton->ContainsSlotName(Layer.Slot));
		}

		~FFixture()
		{
			if (Mount.IsValid()) { FPackageName::UnRegisterMountPoint(Mount); }
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskMontageSequence, "DreamSkill.Animation.MontageBuilder.Sequence",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskMontageSequence::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		const auto Markers = F.Idle->AuthoredSyncMarkers;
		const bool bDirty = F.Idle->GetPackage()->IsDirty();
		const float Length = F.Idle->GetPlayLength();
		F.Layer.bLoop = true;
		FString Error;
		FDreamSkillBoundLayer Bound;
		if (!FDreamSkillMontageBuilder::Build(F.Layer, F.Idle, F.Skeleton, Bound, Error))
		{
			AddError(Error);
			return false;
		}
		UAnimMontage* Wrapper = Bound.Montage.Get();
		if (!TestTrue(TEXT("Single-cycle transient wrapper"), Wrapper && Wrapper->GetPackage() == GetTransientPackage()
			&& Wrapper->HasAnyFlags(RF_Transient) && Wrapper->SlotAnimTracks.Num() == 1
			&& Wrapper->SlotAnimTracks[0].AnimTrack.AnimSegments.Num() == 1
			&& Wrapper->SlotAnimTracks[0].AnimTrack.AnimSegments[0].LoopingCount == 1)) { return false; }
		TestTrue(TEXT("Source, slot, group and duration"), Wrapper->SlotAnimTracks[0].AnimTrack.AnimSegments[0].GetAnimReference() == F.Idle
			&& Wrapper->SlotAnimTracks[0].SlotName == F.Layer.Slot && Bound.Layer.Group == Wrapper->GetGroupName()
			&& Bound.StartSeconds == 0.f && Bound.EndSeconds == Wrapper->GetPlayLength());

		auto* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
		FTestWorldWrapper World;
		if (!TestTrue(TEXT("Matching character and game world"), Mesh && Mesh->GetSkeleton() == F.Skeleton
			&& World.CreateTestWorld(EWorldType::Game))) { return false; }
		auto* Hero = World.GetTestWorld()->SpawnActor<ACharacter>();
		if (!TestNotNull(TEXT("Spawn character"), Hero)) { return false; }
		Hero->GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickMontagesWhenNotRendered;
		Hero->GetMesh()->SetSkeletalMesh(Mesh);
		Hero->GetMesh()->SetAnimInstanceClass(UAnimInstance::StaticClass());
		auto* Anim = Hero->GetMesh()->GetAnimInstance();
		if (!TestTrue(TEXT("Play bound sequence as a real montage"), Anim && Anim->Montage_Play(Wrapper) > 0.f)) { return false; }
		Anim->UpdateAnimation(1.f / 60.f, true);
		TestTrue(TEXT("Playback advances"), Anim->Montage_GetPosition(Wrapper) > 0.f);
		Anim->Montage_Stop(0.f, Wrapper);
		TestTrue(TEXT("Original sequence unchanged"), F.Idle->GetPackage()->IsDirty() == bDirty
			&& F.Idle->GetPlayLength() == Length && F.Idle->AuthoredSyncMarkers == Markers);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskMontageMarkers, "DreamSkill.Animation.MontageBuilder.Markers",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskMontageMarkers::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		// All mutations below target transient fixtures only. Two trimmed repeats occupy
		// the original length. The second section contains one occurrence of Impact.
		// Copy only the animation model. Duplicating the complete editor asset also
		// pulls in unrelated import data while the copy is undergoing compression.
		auto* Sequence = NewObject<UAnimSequence>(GetTransientPackage(), NAME_None, RF_Transient);
		Sequence->SetSkeleton(F.Skeleton);
		if (!TestTrue(TEXT("Create marker fixture"), Sequence->CreateAnimation(F.Idle))) { return false; }
		Sequence->RateScale = 1.f;
		Sequence->AuthoredSyncMarkers.Reset();
		const float Length = Sequence->GetPlayLength();
		auto AddMarker = [&](FName Name, float Time)
		{
			auto& Marker = Sequence->AuthoredSyncMarkers.AddDefaulted_GetRef();
			Marker.MarkerName = Name;
			Marker.Time = Time;
		};
		AddMarker(TEXT("Impact"), Length * 0.375f);
		AddMarker(TEXT("Trimmed"), Length * 0.125f);
		AddMarker(TEXT("Boundary"), Length * 0.75f);
		auto* Montage = UAnimMontage::CreateSlotAnimationAsDynamicMontage(Sequence, F.Layer.Slot);
		if (!TestNotNull(TEXT("Make fixture montage"), Montage)) { return false; }
		auto& Segment = Montage->SlotAnimTracks[0].AnimTrack.AnimSegments[0];
		Sequence->RateScale = 2.f;
		Segment.AnimStartTime = Length * 0.25f;
		Segment.AnimEndTime = Length * 0.75f;
		Segment.AnimPlayRate = 0.5f;
		Segment.LoopingCount = 2;
		if (!TestEqual(TEXT("Add second section"), Montage->AddAnimCompositeSection(TEXT("Follow"), Length * 0.5f), 1)) { return false; }
		const auto Original = Sequence->AuthoredSyncMarkers;
		const FName Next = Montage->CompositeSections[0].NextSectionName;
		FDreamSkillBoundLayer Bound;
		FString Error;
		F.Layer.Section = TEXT("Follow");
		if (!FDreamSkillMontageBuilder::Build(F.Layer, Montage, F.Skeleton, Bound, Error))
		{
			AddError(Error);
			return false;
		}
		TestTrue(TEXT("Reference the supplied montage, keep only section-local markers"), Bound.Montage.Get() == Montage
			&& FMath::IsNearlyEqual(Bound.StartSeconds, Length * 0.5f, UE_KINDA_SMALL_NUMBER) && FMath::IsNearlyEqual(Bound.EndSeconds, Length)
			&& Bound.Markers.Num() == 1 && FMath::IsNearlyEqual(Bound.Markers.FindRef(TEXT("Impact")), Length * 0.625f, UE_KINDA_SMALL_NUMBER));
		TestTrue(TEXT("No mutation of input sections, rates or sync markers"), Montage->CompositeSections[0].NextSectionName == Next
			&& Segment.AnimPlayRate == 0.5f && Sequence->RateScale == 2.f && Sequence->AuthoredSyncMarkers == Original);

		Segment.AnimPlayRate = -0.5f;
		TestTrue(TEXT("Reverse playback measures from the end of the trim"),
			FDreamSkillMontageBuilder::Build(F.Layer, Montage, F.Skeleton, Bound, Error)
			&& FMath::IsNearlyEqual(Bound.Markers.FindRef(TEXT("Impact")), Length * 0.875f, UE_KINDA_SMALL_NUMBER));
		F.Layer.Section = NAME_None;
		TestTrue(TEXT("Ambiguous across both loops"), !FDreamSkillMontageBuilder::Build(F.Layer, Montage, F.Skeleton, Bound, Error)
			&& Error.Contains(TEXT("Impact")));
		F.Layer.Section = TEXT("Follow");
		AddMarker(TEXT("Impact"), Length * 0.50f);
		TestTrue(TEXT("Ambiguous within one section"), !FDreamSkillMontageBuilder::Build(F.Layer, Montage, F.Skeleton, Bound, Error)
			&& Error.Contains(TEXT("Impact")));
		TestTrue(TEXT("Failure preserves the previous result"), FMath::IsNearlyEqual(Bound.Markers.FindRef(TEXT("Impact")), Length * 0.875f, UE_KINDA_SMALL_NUMBER));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskMontageConstraints, "DreamSkill.Animation.MontageBuilder.Constraints",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskMontageConstraints::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		FDreamSkillBoundLayer Bound;
		FString Error;
		auto Reject = [&](const TCHAR* What, const FDreamSkillAnimLayer& Layer, UAnimationAsset* Asset, USkeleton* Skeleton)
		{
			TestTrue(What, !FDreamSkillMontageBuilder::Build(Layer, Asset, Skeleton, Bound, Error)
				&& !Error.IsEmpty() && !Bound.Montage.IsValid());
		};
		Reject(TEXT("Foreign skeleton"), F.Layer, F.Idle, NewObject<USkeleton>());
		FDreamSkillAnimLayer Bad = F.Layer;
		Bad.Slot = TEXT("Dsk_MissingSlot");
		Reject(TEXT("Unknown slot"), Bad, F.Idle, F.Skeleton);
		TestFalse(TEXT("No slot auto-registration"), F.Skeleton->ContainsSlotName(Bad.Slot));
		Bad = F.Layer;
		Bad.Group = TEXT("Dsk_WrongGroup");
		Reject(TEXT("Wrong group"), Bad, F.Idle, F.Skeleton);
		Bad = F.Layer;
		Bad.bAdditive = true;
		Reject(TEXT("Non-additive animation on additive layer"), Bad, F.Idle, F.Skeleton);
		auto* Existing = UAnimMontage::CreateSlotAnimationAsDynamicMontage(F.Idle, F.Layer.Slot);
		if (!TestNotNull(TEXT("Existing montage"), Existing)) { return false; }
		Bad = F.Layer;
		Bad.Section = TEXT("Dsk_MissingSection");
		Reject(TEXT("Unknown montage section"), Bad, Existing, F.Skeleton);
		Reject(TEXT("Sequence cannot invent a named section"), Bad, F.Idle, F.Skeleton);
		Existing->SlotAnimTracks[0].SlotName = TEXT("Dsk_MissingSlot");
		Reject(TEXT("Incompatible authored slot"), F.Layer, Existing, F.Skeleton);

		auto* Attack = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_Attack_01.MM_Attack_01"));
		if (!TestTrue(TEXT("Root-motion attack"), Attack && Attack->HasRootMotion())) { return false; }
		Reject(TEXT("No root motion on a secondary layer"), F.Layer, Attack, F.Skeleton);
		F.Layer.Sync = EDreamSkillSync::Master;
		TestTrue(TEXT("Root motion allowed on master"), FDreamSkillMontageBuilder::Build(F.Layer, Attack, F.Skeleton, Bound, Error)
			&& Bound.Montage->HasRootMotion());
		return !HasAnyErrors();
	}
}
#endif
