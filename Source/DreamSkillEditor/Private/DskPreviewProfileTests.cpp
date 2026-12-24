// Copyright DreamMoon. All Rights Reserved.

#include "DskPreviewProfile.h"
#include "DreamSkillScenePreview.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "HAL/PlatformFileManager.h"
#include "DskWorkspace.h"
#include "Interfaces/IPluginManager.h"
#include "SDskPreview.h"
#include "Animation/AnimSequence.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"

namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPreviewProfileFile, "DreamSkill.Editor.PreviewProfile.File",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FPreviewProfileFile::RunTest(const FString&)
	{
		const FString Root = FPaths::ProjectDir() / TEXT(".tmp") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString Entry = Root / TEXT("Trial.dsks");
		const FString File = FDskPreviewProfile::Path(Entry);
		auto& FS = IFileManager::Get();
		if (!FS.MakeDirectory(*Root, true)) { return false; }
		ON_SCOPE_EXIT { FS.Delete(*File, false); FS.Delete(*Entry, false); FS.DeleteDirectory(*Root); };
		FString Error, Revision, Old;
		FDskPreviewProfile Data, Copy;
		if (!FFileHelper::SaveStringToFile(TEXT("test"), *Entry) ||
			!TestTrue(TEXT("Optional before first save"), FDskPreviewProfile::Read(Entry, Data, Revision, Error) && Revision.IsEmpty())) { return false; }
		Data.Mesh = FSoftObjectPath(TEXT("/Game/Hero.Hero"));
		Data.Opponent = FSoftObjectPath(TEXT("/Game/Enemy.Enemy"));
		Data.MeshToActor = FTransform(FRotator(0, -90, 0), FVector(0, 0, -90));
		Data.bLockRootMotion = true;
		Data.Weapon = FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube"));
		Data.Grip = FTransform(FRotator(0, 0, -90), FVector(0, 44, 0), FVector(.009, .009, 1.12));
		Data.Resources.Add(TEXT("Blade"), FSoftObjectPath(TEXT("/Game/Attack.Attack")));
		if (!TestTrue(TEXT("Save and restore"), Data.Write(Entry, Revision, Error) && FDskPreviewProfile::Read(Entry, Copy, Old, Error)))
		{
			AddError(Error); return false;
		}
		TestTrue(TEXT("References and transforms retained"), Old == Revision && Data.Grip.Equals(Copy.Grip, 1.e-5)
			&& Data.MeshToActor.Equals(Copy.MeshToActor) && Data.Opponent == Copy.Opponent && Data.Weapon == Copy.Weapon && Copy.bLockRootMotion
			&& Data.Resources.OrderIndependentCompareEqual(Copy.Resources));
		Data.Socket = TEXT("hand_l");
		TestTrue(TEXT("Explicit update succeeds"), Data.Write(Entry, Revision, Error));
		TestFalse(TEXT("External change not overwritten"), Copy.Write(Entry, Old, Error));
		Data.Resources.Add(TEXT("Invalid"), FSoftObjectPath(TEXT("/Script/Engine.Actor")));
		TestFalse(TEXT("No script classes"), Data.Write(Entry, Revision, Error));
		TestTrue(TEXT("Failed writes preserve disk state"), FDskPreviewProfile::Read(Entry, Copy, Old, Error)
			&& Copy.Socket == TEXT("hand_l") && Old == Revision);
		auto& Disk = FPlatformFileManager::Get().GetPlatformFile();
		if (Disk.SetReadOnly(*File, true))
		{
			ON_SCOPE_EXIT { Disk.SetReadOnly(*File, false); };
			Copy.Socket = TEXT("other");
			TestFalse(TEXT("Read-only profile cannot be replaced"), Copy.Write(Entry, Old, Error));
			TestTrue(TEXT("Read-only file still present"), FDskPreviewProfile::Read(Entry, Copy, Old, Error)
				&& Copy.Socket == TEXT("hand_l") && Old == Revision);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPreviewProfileWardrobe, "DreamSkill.Editor.PreviewProfile.GlassCourt",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

	bool FPreviewProfileWardrobe::RunTest(const FString&)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (!Plugin) { return false; }
		const FString Root = Plugin->GetBaseDir() / TEXT("Examples/Playground");
		const auto Panel = SNew(SDskPreview);
		const auto Controls = Panel->BindingPanel();
		for (bool bLance : {false, true})
		{
			const FString Entry = Root / (bLance ? TEXT("CourtLance.dsks") : TEXT("CourtBlade.dsks"));
			FWorkspace Doc;
			FString Error;
			if (!Doc.Open(Entry, Error) || !Doc.Valid()) { AddError(TEXT("Could not open ") + Entry + TEXT(": ") + Error); return false; }
			const FString Fingerprint = Doc.Set().Fingerprint;
			Panel->Configure(Doc, TEXT("Air.Cast"));
			auto* Body = Panel->PreviewBody();
			auto* Weapon = Panel->PreviewWeapon();
			if (!TestNotNull(TEXT("Opening the set installs the hero"), Body) ||
				!TestNotNull(TEXT("Weapon proxy restored"), Weapon))
			{
				Panel->RestoreProfile(Error);
				if (!Error.IsEmpty()) { AddError(Error); }
				return false;
			}
			TestEqual(TEXT("Loadout mesh"), Body->GetSkinnedAsset()->GetName(),
				FString(bLance ? TEXT("SKM_Quinn_Simple") : TEXT("SKM_Manny_Simple")));
			TestEqual(TEXT("Weapon mesh"), Weapon->GetStaticMesh()->GetName(), FString(bLance ? TEXT("Cylinder") : TEXT("Cube")));
			TestTrue(TEXT("Ready for sparring"), Panel->Arena->DefaultMesh() && Panel->Arena->DefaultIdle() && Panel->Arena->DefaultFlinch());
			TestEqual(TEXT("All animation slots"), Panel->PreviewProfile().Resources.Num(), 12);
			TestTrue(TEXT("Movement is owned by the game"), Panel->PreviewProfile().bLockRootMotion);
			const bool bDressed = !OutfitOpponent(Doc.Set().SetId).IsNone();
			const int32 Plates = Body->GetAttachChildren().Num();
			TestTrue(TEXT("Preview component ownership stays independent of gameplay actors"),
				Body->GetOwner() == nullptr && Weapon->GetOwner() == nullptr);
			TestTrue(TEXT("Unique scene provider dresses the preview, absent provider retains the static proxy"),
				bDressed ? (Plates > 0 && Weapon->GetAttachChildren().Num() == 1) :
					(Plates == 0 && Weapon->GetAttachChildren().IsEmpty() && Weapon->bRenderInMainPass));
			Panel->Configure(Doc, TEXT("Ultimate.Cast"));
			Panel->Sample(1450);
			const FTransform First = Weapon->GetComponentTransform();
			TestTrue(TEXT("Follows the right hand"), Weapon->IsVisible() && First.Equals(
				Panel->PreviewProfile().Grip * Body->GetSocketTransform(TEXT("hand_r")), 1.e-3));
			Panel->Sample(150);
			TestFalse(TEXT("Pose drives the weapon"), Weapon->GetComponentTransform().Equals(First, 1.e-3));
			Panel->Sample(1450);
			TestTrue(TEXT("Seeking is repeatable"), Weapon->GetComponentTransform().Equals(First, 1.e-3));
			TestEqual(TEXT("Scrubbing never duplicates armor"), Body->GetAttachChildren().Num(), Plates);
			if (bDressed)
			{
				Panel->UpdatePartners(3, true, false);
				auto* Left = Panel->Arena->PartnerBody(0);
				auto* Right = Panel->Arena->PartnerBody(2);
				if (!TestTrue(TEXT("Separate dressed opponent rigs"), Left && Right && Left != Right &&
					!Left->GetAttachChildren().IsEmpty() && !Right->GetAttachChildren().IsEmpty())) { return false; }
				Panel->UpdatePartners(1, false, false);
				TestTrue(TEXT("Reducing opponent count releases only removed outfits"),
					!Left->GetAttachChildren().IsEmpty() && Right->GetAttachChildren().IsEmpty());
				Panel->UpdatePartners(0, false, false);
				TestTrue(TEXT("Solo mode releases opponent outfits"), Left->GetAttachChildren().IsEmpty());
				if (!TestTrue(TEXT("Only the procedurally forged surface is rendered"),
					Weapon->GetAttachChildren().Num() == 1 && !Weapon->bRenderInMainPass && !Weapon->bRenderInDepthPass)) { return false; }
				TWeakObjectPtr<USceneComponent> Previous = Weapon->GetAttachChildren()[0].Get();
				if (!Panel->RestoreProfile(Error)) { AddError(Error); return false; }
				TestTrue(TEXT("Reload rebuilds the outfit exactly once"),
					Body->GetAttachChildren().Num() == Plates && Weapon->GetAttachChildren().Num() == 1 &&
					(!Previous.IsValid() || !Previous->IsRegistered()));
			}
			TestTrue(TEXT("Document remains unchanged"), !Doc.Dirty() && Fingerprint == Doc.Set().Fingerprint);
			Panel->ClearBindings();
			TestTrue(TEXT("Clear removes attachments and restores the original render pass"),
				Body->GetAttachChildren().IsEmpty() && Weapon->GetAttachChildren().IsEmpty() && Weapon->bRenderInMainPass);
			TestTrue(TEXT("No cross-document actors"), !Panel->PreviewBody() && !Panel->PreviewWeapon() && !Panel->Arena->DefaultMesh());
		}
		return true;
	}
}
#endif
