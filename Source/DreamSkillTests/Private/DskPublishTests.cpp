// Copyright DreamMoon. All Rights Reserved.

#include "DskPublish.h"
#include "DreamSkillExecution.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PackageTools.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::PublishTests
{
	using namespace Compiler;

	static FCompiledSet BuildInput()
	{
		FCompiledSet Set;
		Set.SetId = TEXT("Rin");
		Set.SourceFile = TEXT("Combat/Rin.dsks");
		Set.Fingerprint = TEXT("abc001");
		Set.Character = TEXT("BP_Rin");
		Set.Tree = TEXT("HeroCombat");
		Set.Backend = TEXT("GAS");
		Set.AnimBlueprint = TEXT("AB_Rin");
		Set.AnimSet = TEXT("DAS_Rin");
		Set.InputGroups.Add(TEXT("Attack"), TEXT("[Input.Light]"));
		Set.ChannelSettings.Add(TEXT("Body"), TEXT("FullBody"));
		Set.Roles.Add(TEXT("Hero"), TEXT("Self"));
		Set.Inputs.Add(TEXT("IA_Light"), TEXT("Input.Light"));
		Set.Channels.Add(TEXT("Body"), TEXT("FullBody"));
		Set.Dependencies.Add(TEXT("Combat/Sword.dsk"));
		Set.DeferredBindings.Add(TEXT("AB_Rin"));
		auto& Skill = Set.Slots.Add(TEXT("Sword"));
		Skill.SkillId = TEXT("SwordCombo");
		Skill.Entry = TEXT("Attack");
		auto& Action = Skill.Actions.AddDefaulted_GetRef();
		Action.Id = Skill.Entry;
		Action.DurationMs = 850;
		return Set;
	}

	// A fresh, private mount makes actual editor-format saves independent of project content.
	struct FDestination
	{
		const FString Name = TEXT("DreamSkillPublish_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString Folder = TEXT("/Game/") + Name;
		const FString PackagePath = Folder / TEXT("Rin");
		const FString ObjectPath = PackagePath + TEXT(".Rin");
		const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp") / Name);
		const FString Filename = Directory / TEXT("Rin.uasset");
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;

		bool Open()
		{
			if (FPaths::DirectoryExists(Directory) || !IFileManager::Get().MakeDirectory(*Directory, true)) { return false; }
			Mount = FPackageName::RegisterMountPoint(Folder + TEXT("/"), Directory + TEXT("/"));
			FString Output;
			return Mount.IsValid() && FPackageName::TryConvertLongPackageNameToFilename(PackagePath, Output, FPackageName::GetAssetPackageExtension())
				&& FPaths::IsSamePath(Output, Filename);
		}

		bool Unload()
		{
			if (UPackage* Package = FindPackage(nullptr, *PackagePath))
			{
				FText Error;
				const TArray<UPackage*> Packages = { Package };
				UPackageTools::UnloadPackages(Packages, Error);
				if (!Error.IsEmpty()) { return false; }
			}
			return !FindObject<UObject>(nullptr, *ObjectPath);
		}

		~FDestination()
		{
			if (!Mount.IsValid()) { return; }
			if (auto* Asset = FindObject<UDreamSkillSet>(nullptr, *ObjectPath))
			{
				Asset->GetPackage()->SetDirtyFlag(false);
				FAssetRegistryModule::AssetDeleted(Asset);
			}
			Unload();
			FPackageName::UnRegisterMountPoint(Mount);
			// A directory watcher may still have a transient read handle after unmount.
			auto& Files = FPlatformFileManager::Get().GetPlatformFile();
			for (int32 I = 0; I < 30 && Files.FileExists(*Filename); ++I)
			{
				if (Files.DeleteFile(*Filename)) { break; }
				FPlatformProcess::Sleep(0.02f);
			}
			if (Files.FileExists(*Filename)) { IFileManager::Get().Delete(*Filename, false, true); }
			IFileManager::Get().DeleteDirectory(*Directory, false, false);
		}
	};

	static bool Publish(FAutomationTestBase& Test, const FCompiledSet& Input, const FDestination& Dest, UDreamSkillSet*& Out, bool bSave = true)
	{
		TArray<FIssue> Issues;
		if (!PublishSet(Input, Dest.Folder, bSave, Out, Issues) || !Out || !Issues.IsEmpty())
		{
			Test.AddError(Issues.IsEmpty() ? FString(TEXT("PublishSet returned no valid result.")) : Issues[0].Diagnostic.Message);
			return false;
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillPublishRevisions, "DreamSkill.Compiler.Publish.Revisions",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSkillPublishRevisions::RunTest(const FString& Parameters)
	{
		FDestination Dest;
		if (!TestTrue(TEXT("Create private mount"), Dest.Open())) { return false; }
		FCompiledSet Input = BuildInput();
		UDreamSkillSet* Preview = nullptr;
		if (!Publish(*this, Input, Dest, Preview, false)) { return false; }
		TestTrue(TEXT("Preview creates neither file nor target package"), Preview->GetPackage() == GetTransientPackage()
			&& !FPaths::FileExists(Dest.Filename) && !FindPackage(nullptr, *Dest.PackagePath));

		UDreamSkillSet* Asset = nullptr;
		if (!Publish(*this, Input, Dest, Asset)) { return false; }
		TestTrue(TEXT("Saved first revision"), Asset->Version == 1 && Asset->GetPathName() == Dest.ObjectPath
			&& FPaths::FileExists(Dest.Filename) && !Asset->GetPackage()->IsDirty());
		const TWeakObjectPtr<UDreamSkillSet> BeforeUnload(Asset);
		Asset = nullptr;
		if (!TestTrue(TEXT("Unload first revision before reopening"), Dest.Unload() && !BeforeUnload.IsValid())
			|| !Publish(*this, Input, Dest, Asset)) { return false; }
		if (!TestTrue(TEXT("Reopened the generated subobject"), Asset->Version == 1 && Asset->FindSkill(TEXT("Sword"))
			&& Asset->Skills.FindChecked(TEXT("Sword"))->GetOuter() == Asset)) { return false; }
		TestTrue(TEXT("Assembly metadata survives disk round trip"), Asset->AnimBlueprint == Input.AnimBlueprint
			&& Asset->AnimSet == Input.AnimSet && Asset->Roles.FindRef(TEXT("Hero")) == TEXT("Self")
			&& Asset->ChannelSettings.FindRef(TEXT("Body")) == TEXT("FullBody")
			&& Asset->InputGroups.FindRef(TEXT("Attack")) == TEXT("[Input.Light]")
			&& Asset->Dependencies == Input.Dependencies && Asset->DeferredBindings == Input.DeferredBindings);

		FDreamSkillPublication Publication;
		FDreamSkillExecution Running;
		FString Error;
		TStrongObjectPtr<UDreamSkillAsset> Old(Asset->Skills.FindChecked(TEXT("Sword")).Get());
		if (!TestTrue(TEXT("Pin first version"), Publication.Publish(Old->Definition, Error) && Running.Begin(FGuid::NewGuid(), Publication)))
		{
			return false;
		}
		UDreamSkillSet* Same = nullptr;
		if (!Publish(*this, Input, Dest, Same)) { return false; }
		TestTrue(TEXT("Same fingerprint reuses both objects"), Same == Asset && Same->FindSkill(TEXT("Sword")) == &Old->Definition);
		Input.Fingerprint = TEXT("abc002");
		Input.Slots.FindChecked(TEXT("Sword")).Actions[0].DurationMs = 975;
		if (!Publish(*this, Input, Dest, Preview, false)) { return false; }
		TestTrue(TEXT("Transient rebuild leaves current entry alone"), Preview != Asset && Preview->Version == 2 && Asset->Version == 1);
		UDreamSkillSet* New = nullptr;
		if (!Publish(*this, Input, Dest, New)) { return false; }
		const auto* Latest = New->FindSkill(TEXT("Sword"));
		TestTrue(TEXT("Stable set, new skill revision"), New == Asset && Latest && Latest != &Old->Definition
			&& New->Version == 2 && Latest->Version == 2 && Latest->Actions[0].DurationMs == 975);
		TestTrue(TEXT("Old skill object and running cast unchanged"), Old->Definition.Actions[0].DurationMs == 850
			&& Running.GetDefinition()->Actions[0].DurationMs == 850 && Running.GetHandle().Version == 1);
		FDreamSkillExecution Following;
		TestTrue(TEXT("Next cast acquires the new definition"), Latest && Publication.Publish(*Latest, Error)
			&& Following.Begin(FGuid::NewGuid(), Publication) && Following.GetHandle().Version == 2);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillPublishProtection, "DreamSkill.Compiler.Publish.Protection",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSkillPublishProtection::RunTest(const FString& Parameters)
	{
		FDestination Dest;
		if (!TestTrue(TEXT("Create private mount"), Dest.Open())) { return false; }
		FCompiledSet Original = BuildInput();
		UDreamSkillSet* Asset = nullptr;
		if (!Publish(*this, Original, Dest, Asset)) { return false; }
		TArray<uint8> Saved;
		if (!TestTrue(TEXT("Read saved asset"), FFileHelper::LoadFileToArray(Saved, *Dest.Filename))) { return false; }
		const auto* FirstSkill = Asset->FindSkill(TEXT("Sword"));
		auto Refuse = [&](const FCompiledSet& Input, const FString& Folder, const TCHAR* Reason, const TCHAR* Code)
		{
			UDreamSkillSet* Out = Asset;
			TArray<FIssue> Issues;
			TestTrue(Reason, !PublishSet(Input, Folder, true, Out, Issues) && !Issues.IsEmpty()
				&& (!Code || Issues.Last().Diagnostic.Code == Code) && Out == Asset);
			TArray<uint8> Current;
			TestTrue(TEXT("Prior revision preserved in memory and on disk"), Asset->Version == 1
				&& Asset->Fingerprint == Original.Fingerprint && Asset->FindSkill(TEXT("Sword")) == FirstSkill
				&& FFileHelper::LoadFileToArray(Current, *Dest.Filename) && Current == Saved);
		};

		FCompiledSet Bad = Original;
		Bad.SourceFile = TEXT("Other/Rin.dsks");
		Refuse(Bad, Dest.Folder, TEXT("Foreign source with same fingerprint"), TEXT("DSK7105"));
		Refuse(Original, TEXT("/Engine/Forbidden"), TEXT("Outside game mount"), TEXT("DSK7102"));
		Bad = Original;
		Bad.Fingerprint = TEXT("abc002");
		Asset->GetPackage()->SetDirtyFlag(true);
		Refuse(Bad, Dest.Folder, TEXT("Unsaved editor changes"), TEXT("DSK7103"));
		TestTrue(TEXT("Dirty state retained"), Asset->GetPackage()->IsDirty());
		Asset->GetPackage()->SetDirtyFlag(false);

		auto& Files = FPlatformFileManager::Get().GetPlatformFile();
		if (!TestTrue(TEXT("Protect test package"), Files.SetReadOnly(*Dest.Filename, true))) { return false; }
		Refuse(Bad, Dest.Folder, TEXT("Read-only destination"), TEXT("DSK7108"));
		if (!TestTrue(TEXT("Unprotect test package"), Files.SetReadOnly(*Dest.Filename, false))) { return false; }

		Bad.Slots.FindChecked(TEXT("Sword")).Entry = TEXT("Absent");
		Refuse(Bad, Dest.Folder, TEXT("Invalid candidate"), TEXT("DSK7107"));
		Bad = Original;
		Bad.Fingerprint = TEXT("abc003");
		Bad.Stages.Add(TEXT("Broken"));
		Refuse(Bad, Dest.Folder, TEXT("Stage attachment failure after swapping fields"), nullptr);
		TestTrue(TEXT("Rollback leaves a clean package"), !Asset->GetPackage()->IsDirty() && Asset->Stages.IsEmpty());

		Asset->GetPackage()->GetMetaData().RemoveValue(Asset, TEXT("DreamSkill.Generator"));
		Asset->GetPackage()->SetDirtyFlag(false);
		Refuse(Original, Dest.Folder, TEXT("An unmarked set cannot be claimed"), TEXT("DSK7105"));
		if (!TestTrue(TEXT("Drop test-only metadata mutation"), Dest.Unload())) { return false; }
		Asset = nullptr;
		if (!Publish(*this, Original, Dest, Asset)) { return false; }
		TestTrue(TEXT("Reload last good definition"), Asset->Version == 1 && Asset->FindSkill(TEXT("Sword"))
			&& Asset->FindSkill(TEXT("Sword"))->Actions[0].DurationMs == 850);
		return !HasAnyErrors();
	}
}
#endif
