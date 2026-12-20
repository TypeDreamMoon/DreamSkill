// Copyright DreamMoon. All Rights Reserved.

#include "DskSkillTransfer.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "DskTemplateLibrary.h"
#include "DskWorkspace.h"
#include "SDskPreview.h"
#include "SDskTemplateWizard.h"
#include "SDskWorkspace.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Editor
{
	namespace Delivery
	{
		static FString Folder()
		{
			FString Name;
			FGuid Id;
			if (!FParse::Value(FCommandLine::Get(), TEXT("DreamSkillDeliveryId="), Name) ||
				!FGuid::ParseExact(Name, EGuidFormats::Digits, Id)) { return {}; }
			return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp/DreamSkillDelivery") /
				Id.ToString(EGuidFormats::Digits));
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOnboardingCapture, "DreamSkillDelivery.CreateAndExport",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

	bool FOnboardingCapture::RunTest(const FString&)
	{
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("AnimationData")))
		{
			AddError(TEXT("Enable AnimationData before the mannequin handoff test.")); return false;
		}
		const FString Root = Delivery::Folder();
		if (Root.IsEmpty() || FPaths::DirectoryExists(Root))
		{
			AddError(TEXT("Supply a fresh -DreamSkillDeliveryId=<32 hex digits> for this file-creation test.")); return false;
		}

		TArray<Templates::FTemplate> Catalog;
		TArray<FString> Errors;
		Templates::Discover(Catalog, Errors, Root / TEXT("Library"));
		auto Window = SNew(SDskWorkspace);
		ON_SCOPE_EXIT { Window->ClosePanes(); };
		for (const auto* Name : { TEXT("Melee"), TEXT("Door") })
		{
			const bool bCombat = FCString::Strcmp(Name, TEXT("Melee")) == 0;
			const auto* Template = Catalog.FindByPredicate([Name](const auto& Entry) { return Entry.Id == Name; });
			if (!TestNotNull(Name, Template)) { return false; }
			Templates::FOptions Options{Root / TEXT("Created"), FString(TEXT("Training")) + Name, FString(TEXT("Trial")) + Name};
			FString Error, Destination;
			Templates::FPreview Review, Built;
			if (!Templates::Preview(*Template, Options, Review, Error) ||
				!Templates::Create(*Template, Options, Built, Error, &Review))
			{
				AddError(Error); return false;
			}
			FDskTemplateAssets Assets;
			Assets.State = Built.State;
			if (bCombat)
			{
				const FString MountRoot = TEXT("/Game/Characters/");
				TRefCountPtr<UE::PackageName::IMountPoint> Mount;
				if (!FPackageName::MountPointExists(MountRoot) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
				{
					const auto Content = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
					Mount = FPackageName::RegisterMountPoint(MountRoot, Content);
				}
				ON_SCOPE_EXIT { if (Mount) { FPackageName::UnRegisterMountPoint(Mount); } };
				Assets.Mesh.Reset(LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple")));
				auto* Sequence = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_Attack_01.MM_Attack_01"));
				if (!TestTrue(TEXT("Template mannequin resources"), Assets.Mesh && Sequence)) { return false; }
				Assets.Resources.Add(Built.State, TStrongObjectPtr<UObject>(Sequence));
			}
			Window->CreatedFromTemplate(Built.SetPath, Built.State, Assets);
			auto& Doc = *Window->Document;
			if (!TestTrue(TEXT("Wizard hands the selected state to the workspace"), Doc.Valid() && Window->Selected == Built.State &&
				Window->TemplateReferences.Num() == (bCombat ? 2 : 0))) { return false; }
			const auto File = Options.SkillId + TEXT(".dsk");
			const FString Original = Doc.Draft(File);
			const FString Draft = Original + TEXT("\n// Local edit verified in the receiving project.\n");
			if (!Doc.ApplyDraft(File, Draft, Error) || !Transfer::Export(Doc, Root / TEXT("Migrated"), Destination, Error))
			{
				AddError(Error); return false;
			}
			const FString Fingerprint = Doc.Set().Fingerprint;
			FString Unexpected;
			TestTrue(TEXT("No overwrite on repeat"), !Transfer::Export(Doc, Root / TEXT("Migrated"), Unexpected, Error) && Unexpected.IsEmpty());
			TestTrue(TEXT("Cannot export under the source"), !Transfer::Export(Doc, Doc.Root(), Unexpected, Error));
			TestTrue(TEXT("Local undo and file remain intact"), Doc.Dirty() && Doc.MatchesDisk(File) && Doc.Undo() && Doc.Draft(File) == Original);
			if (!TestTrue(TEXT("Recompile the copied draft"), Window->Open(Destination) && Doc.Valid() &&
				Doc.Set().Fingerprint == Fingerprint && Doc.Draft(File) == Draft && !Doc.Dirty() &&
				Window->TemplateReferences.Num() == (bCombat ? 2 : 0))) { return false; }
			AddInfo(FString::Printf(TEXT("TRANSFER set=%s state=%s files=%d bindings=%d hash=%s"),
				*Options.SetId, *Built.State.ToString(), Doc.Set().Dependencies.Num(), Window->TemplateReferences.Num(), *Fingerprint));
		}
		AddInfo(TEXT("Folder ") + Root);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNoAnimationData, "DreamSkillDelivery.MissingAnimationData",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	bool FNoAnimationData::RunTest(const FString&)
	{
		if (!TestFalse(TEXT("Test with AnimationData turned off"), FModuleManager::Get().IsModuleLoaded(TEXT("AnimationData")))) { return false; }
		auto Preview = SNew(SDskPreview);
		TestFalse(TEXT("Do not load a sequence without its model provider"), Preview->LoadMannequin());
		TArray<Templates::FTemplate> Catalog;
		TArray<FString> Issues;
		Templates::Discover(Catalog, Issues);
		const auto* Door = Catalog.FindByPredicate([](const auto& Item) { return Item.Id == TEXT("Door"); });
		Templates::FPreview Built;
		FString Error;
		const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp") / FGuid::NewGuid().ToString());
		TestTrue(TEXT("Source-only template remains available"), Door && Templates::Preview(*Door, { Root, TEXT("FreeSet"), TEXT("FreeDoor") }, Built, Error));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrainingMigration, "DreamSkillDelivery.VerifyMigration",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

	bool FTrainingMigration::RunTest(const FString&)
	{
		const FString Root = Delivery::Folder();
		if (Root.IsEmpty()) { AddError(TEXT("Missing delivery selection.")); return false; }
		for (const auto* Name : { TEXT("Melee"), TEXT("Door") })
		{
			const FString Id = FString(TEXT("Training")) + Name;
			const FString Path = Root / TEXT("Migrated") / Id / (Id + TEXT(".dsks"));
			const bool bCombat = Id == TEXT("TrainingMelee");
			FWorkspace Receiving;
			FString Error;
			Transfer::FBindings Binding;
			if (!Receiving.Open(Path, Error) || !Receiving.Valid() || !Transfer::Read(Path, Binding, Error))
			{
				AddError(TEXT("Cannot load ") + Id + TEXT(" ") + Error); return false;
			}
			auto Panel = SNew(SDskWorkspace);
			ON_SCOPE_EXIT { Panel->ClosePanes(); };
			TestTrue(TEXT("Draft and dependencies restored"), Receiving.Set().SetId == FName(*Id) &&
				Receiving.Draft(FString(TEXT("Trial")) + Name + TEXT(".dsk")).Contains(TEXT("Local edit verified")) &&
				Binding.References.Num() == (bCombat ? 2 : 0) && Panel->Open(Path) && Panel->Document->Valid());
			if (bCombat)
			{
				TestTrue(TEXT("Restored typed mesh and animation in a fresh editor process"),
					Panel->TemplateReferences.Num() == 2 && Panel->Status.Contains(TEXT("已恢复模板预览资源")));
			}
			AddInfo(FString::Printf(TEXT("TRANSFER set=%s files=%d bindings=%d hash=%s"), *Id,
				Receiving.Set().Dependencies.Num(), Binding.References.Num(), *Receiving.Set().Fingerprint));
		}
		return !HasAnyErrors();
	}
}
#endif
