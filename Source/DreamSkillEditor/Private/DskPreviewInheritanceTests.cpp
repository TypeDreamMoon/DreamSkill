// Copyright DreamMoon. All Rights Reserved.

#include "DskPreviewProfile.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskSkillTransfer.h"
#include "DskWorkspace.h"
#include "SDskPreview.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Editor::Tests
{
	struct FProfileFolder
	{
		const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp") /
			(TEXT("PreviewProfiles-") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		const FString Source = Root / TEXT("Source");
		const FString Entry = Source / TEXT("Demo.dsks");
		bool bOwn = false;

		bool Init(FWorkspace& Doc, FString& Error)
		{
			bOwn = !FPaths::DirectoryExists(Root) && IFileManager::Get().MakeDirectory(*Source, true);
			return bOwn &&
				FFileHelper::SaveStringToFile(TEXT("SkillSet Demo {\n Backend = GAS\n Skills { Sword = Strike }\n}"), *Entry) &&
				FFileHelper::SaveStringToFile(TEXT("Skill Strike {\n Entry = Cast\n Ability = GA_DreamSkill\n Action Cast {\n")
					TEXT(" Duration = 500ms\n Transitions { Exit -> End on Completed }\n }\n}"), *(Source / TEXT("Strike.dsk"))) &&
				Doc.Open(Entry, Error) && Doc.Valid();
		}

		~FProfileFolder()
		{
			if (!bOwn) { return; }
			auto& Files = IFileManager::Get();
			for (const FString& Folder : {Source, Root / TEXT("Demo")})
			{
				for (const TCHAR* Name : {TEXT("Demo.dsks"), TEXT("Strike.dsk"), TEXT("Unit.preview.json"), TEXT("Kit.preview.json"),
					TEXT("Demo.preview.json"), TEXT("Backup.preview.json")})
				{
					Files.Delete(*(Folder / Name), false);
				}
				Files.DeleteDirectory(*Folder);
			}
			Files.DeleteDirectory(*Root);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSharedPreviewFile, "DreamSkill.Editor.PreviewProfile.Inheritance",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSharedPreviewFile::RunTest(const FString&)
	{
		FProfileFolder Files;
		FWorkspace Doc;
		FString Error;
		if (!TestTrue(TEXT("Load test set"), Files.Init(Doc, Error))) { AddError(Error); return false; }
		FDskPreviewProfile Unit;
		Unit.Mesh = FSoftObjectPath(TEXT("/Game/Hero.Hero"));
		Unit.Resources.Add(TEXT("Strike"), FSoftObjectPath(TEXT("/Game/Cut.Cut")));
		Unit.Resources.Add(TEXT("Walk"), FSoftObjectPath(TEXT("/Game/Walk.Walk")));
		TestFalse(TEXT("Reject path traversal"), Unit.CreateShared(Files.Entry, TEXT("../Unit"), Error));
		TestFalse(TEXT("Protect another set ID"), Unit.CreateShared(Files.Entry, TEXT("Demo"), Error));
		if (!TestTrue(TEXT("New shared character"), Unit.CreateShared(Files.Entry, TEXT("Unit"), Error))) { return false; }
		TestFalse(TEXT("No overwrites"), Unit.CreateShared(Files.Entry, TEXT("Unit"), Error));
		const FString Kit = Files.Source / TEXT("Kit.preview.json");
		if (!FFileHelper::SaveStringToFile(TEXT(R"({"Version":2,"Base":"Unit.preview.json","Weapon":"/Game/Sword.Sword"})"), *Kit))
		{
			return false;
		}
		FDskPreviewProfile Variant;
		if (!FDskPreviewProfile::FromBase(Files.Entry, TEXT("Kit.preview.json"), Variant, Error)) { AddError(Error); return false; }
		Variant.Socket = TEXT("hand_l");
		Variant.Resources.Remove(TEXT("Strike"));
		Variant.Resources.Add(TEXT("Slide"), FSoftObjectPath(TEXT("/Game/Slide.Slide")));
		FString Revision;
		if (!TestTrue(TEXT("New loadout delta"), Variant.Write(Files.Entry, Revision, Error))) { AddError(Error); return false; }
		TestTrue(TEXT("Only authored differences on disk"), Revision.Contains(TEXT("Kit.preview.json")) &&
			!Revision.Contains(TEXT("Mesh")) && !Revision.Contains(TEXT("Weapon")) && !Revision.Contains(TEXT("Walk")) &&
			Revision.Contains(TEXT("hand_l")) && Revision.Contains(TEXT("Slide")) && Revision.Contains(TEXT("null")));

		FString Migrated, Other;
		FDskPreviewProfile Copy;
		if (!Transfer::Export(Doc, Files.Root, Migrated, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Migration includes the exact inherited chain"),
			FDskPreviewProfile::Read(Migrated, Copy, Other, Error) && Revision == Other &&
			Copy.Ancestors.OrderIndependentCompareEqual(Variant.Ancestors) && Copy.Dependencies.Num() == 3 &&
			Copy.Resources.OrderIndependentCompareEqual(Variant.Resources) && Copy.Weapon == Variant.Weapon && Copy.Mesh == Unit.Mesh);

		if (!FFileHelper::SaveStringToFile(TEXT(R"({"Version":2,"Base":"Unit.preview.json","Weapon":"/Game/Spear.Spear"})"), *Kit))
		{
			return false;
		}
		Variant.Socket = TEXT("hand_r");
		TestFalse(TEXT("Stale base prevents overwrite"), Variant.Write(Files.Entry, Revision, Error));
		TestTrue(TEXT("Base edit propagates without changing the delta"), FDskPreviewProfile::Read(Files.Entry, Copy, Other, Error) &&
			Revision == Other && Copy.Socket == TEXT("hand_l") && Copy.Weapon.ToString() == TEXT("/Game/Spear.Spear"));
		Copy.Detach();
		TestTrue(TEXT("Standalone save removes dependencies"), Copy.Write(Files.Entry, Other, Error) &&
			FDskPreviewProfile::Read(Files.Entry, Variant, Revision, Error) && Variant.BaseFile().IsEmpty() &&
			Variant.Ancestors.IsEmpty() && Variant.Weapon == Copy.Weapon && Variant.Resources.OrderIndependentCompareEqual(Copy.Resources));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSharedPreviewPanel, "DreamSkill.Editor.PreviewProfile.SharedPanel",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

	bool FSharedPreviewPanel::RunTest(const FString&)
	{
		FProfileFolder Files;
		FWorkspace Doc;
		FString Error;
		if (!Files.Init(Doc, Error)) { AddError(Error); return false; }
		FDskPreviewProfile Unit;
		Unit.Mesh = FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
		Unit.Weapon = FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube"));
		Unit.MeshToActor = FTransform(FRotator(0, -90, 0), FVector(0, 0, -90));
		if (!Unit.CreateShared(Files.Entry, TEXT("Unit"), Error)) { AddError(Error); return false; }
		Unit.Weapon = FSoftObjectPath(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
		if (!Unit.CreateShared(Files.Entry, TEXT("Kit"), Error)) { AddError(Error); return false; }
		const auto Panel = SNew(SDskPreview);
		const auto Controls = Panel->BindingPanel();
		Panel->Configure(Doc, TEXT("Sword.Cast"));
		if (!TestTrue(TEXT("Choose shared profile on a new set"), Panel->InheritProfile(TEXT("Unit.preview.json"), false, Error) &&
			Panel->PreviewBody() && Panel->PreviewWeapon() && Panel->PreviewWeapon()->GetStaticMesh()->GetName() == TEXT("Cube")))
		{
			AddError(Error); return false;
		}
		TestTrue(TEXT("Change parent and preserve local weapon"), Panel->InheritProfile(TEXT("Kit.preview.json"), true, Error) &&
			Panel->SaveProfile(Error) && Panel->RestoreProfile(Error) && Panel->PreviewProfile().BaseFile() == TEXT("Kit.preview.json") &&
			Panel->PreviewProfile().Weapon.ToString() == TEXT("/Engine/BasicShapes/Cube.Cube"));
		TestFalse(TEXT("Reject a self reference"), Panel->InheritProfile(TEXT("Demo.preview.json"), false, Error));
		TestTrue(TEXT("Discard local overrides without touching disk"), Panel->InheritProfile(TEXT("Kit.preview.json"), false, Error) &&
			Panel->PreviewProfile().Weapon == Unit.Weapon && Panel->RestoreProfile(Error) && Panel->PreviewProfile().Weapon != Unit.Weapon);
		TestTrue(TEXT("Standalone shared snapshot"), Panel->CreateSharedProfile(TEXT("Backup"), Error) &&
			!Doc.Dirty() && FPaths::FileExists(Files.Source / TEXT("Backup.preview.json")));
		return !HasAnyErrors();
	}
}
#endif
