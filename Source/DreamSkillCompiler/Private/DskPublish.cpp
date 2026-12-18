// Copyright DreamMoon. All Rights Reserved.

#include "DskPublish.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/FileManager.h"
#include "Misc/FeedbackContext.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"

namespace UE::DreamSkill::Compiler::PublishPrivate
{
	static bool ValidIdentity(const FCompiledSet& Set)
	{
		if (Set.SetId.IsNone() || Set.Fingerprint.IsEmpty() || !FPaths::IsRelative(Set.SourceFile)
			|| !Set.SourceFile.EndsWith(TEXT(".dsks")) || Set.SourceFile.Contains(TEXT(":"))
			|| Set.SourceFile.Contains(TEXT("\\")) || Set.SourceFile.Contains(TEXT("//")))
		{
			return false;
		}
		for (const TCHAR Ch : Set.Fingerprint)
		{
			if (!FChar::IsHexDigit(Ch)) { return false; }
		}
		const FString Source = TEXT("/") + Set.SourceFile;
		return !Source.Contains(TEXT("/../")) && !Source.Contains(TEXT("/./"));
	}

	static void Prepare(const FCompiledSet& Set, int32 Version, UDreamSkillSet& Next)
	{
		Next.SetId = Set.SetId;
		Next.Version = Version;
		Next.Character = Set.Character;
		Next.Backend = Set.Backend;
		Next.Tree = Set.Tree;
		Next.FrameRate = Set.FrameRate;
		Next.InputBufferMs = Set.InputBufferMs;
		Next.Inputs = Set.Inputs;
		Next.Channels = Set.Channels;
		Next.Roles = Set.Roles;
		Next.RoleDeclarations = Set.RoleDeclarations;
		Next.AnimBlueprint = Set.AnimBlueprint;
		Next.AnimSet = Set.AnimSet;
		Next.ChannelSettings = Set.ChannelSettings;
		Next.InputGroups = Set.InputGroups;
		Next.Routes = Set.Routes;
		Next.Fingerprint = Set.Fingerprint;
		Next.SourceFile = Set.SourceFile;
		Next.Dependencies = Set.Dependencies;
		Next.DeferredBindings = Set.DeferredBindings;
		for (const auto& Pair : Set.Slots)
		{
			auto* Child = NewObject<UDreamSkillAsset>(&Next);
			Child->Definition = Pair.Value;
			Child->Definition.Version = Version;
			Next.Skills.Add(Pair.Key, Child);
		}
	}

#if WITH_EDITOR
	// The old state stays strongly reachable through the temporary set during save.
	// No existing skill or stage is modified, including on a failed replacement.
	static void ExchangeRevision(UDreamSkillSet& A, UDreamSkillSet& B)
	{
		Swap(A.SetId, B.SetId);
		Swap(A.Version, B.Version);
		Swap(A.Character, B.Character);
		Swap(A.Backend, B.Backend);
		Swap(A.Tree, B.Tree);
		Swap(A.FrameRate, B.FrameRate);
		Swap(A.InputBufferMs, B.InputBufferMs);
		Swap(A.Inputs, B.Inputs);
		Swap(A.Channels, B.Channels);
		Swap(A.Roles, B.Roles);
		Swap(A.RoleDeclarations, B.RoleDeclarations);
		Swap(A.AnimBlueprint, B.AnimBlueprint);
		Swap(A.AnimSet, B.AnimSet);
		Swap(A.ChannelSettings, B.ChannelSettings);
		Swap(A.InputGroups, B.InputGroups);
		Swap(A.Skills, B.Skills);
		Swap(A.Routes, B.Routes);
		Swap(A.Stages, B.Stages);
		Swap(A.Fingerprint, B.Fingerprint);
		Swap(A.SourceFile, B.SourceFile);
		Swap(A.Dependencies, B.Dependencies);
		Swap(A.DeferredBindings, B.DeferredBindings);
	}

	static constexpr const TCHAR* GeneratorKey = TEXT("DreamSkill.Generator");
	static constexpr const TCHAR* Generator = TEXT("DreamSkill.PublishSet.v1");
	static constexpr const TCHAR* SourceKey = TEXT("DreamSkill.Source");
	static constexpr const TCHAR* SetKey = TEXT("DreamSkill.SetId");

	static bool OwnedBy(const UDreamSkillSet& Asset, const FCompiledSet& Set)
	{
		FMetaData& Manifest = Asset.GetPackage()->GetMetaData();
		return Asset.GetClass() == UDreamSkillSet::StaticClass() && Asset.SetId == Set.SetId
			&& Asset.SourceFile.Equals(Set.SourceFile, ESearchCase::CaseSensitive)
			&& Manifest.GetValue(&Asset, GeneratorKey).Equals(Generator, ESearchCase::CaseSensitive)
			&& Manifest.GetValue(&Asset, SourceKey).Equals(Set.SourceFile, ESearchCase::CaseSensitive)
			&& Manifest.GetValue(&Asset, SetKey).Equals(Set.SetId.ToString(), ESearchCase::CaseSensitive);
	}

	static bool Save(UDreamSkillSet& Asset, const FString& Filename)
	{
		// The synchronous package writer creates temporary output, backs up the original
		// files and restores them if finalization fails. Never write directly to the uasset.
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		Args.Error = GWarn;
		Args.bSlowTask = false;
		return UPackage::Save(Asset.GetPackage(), &Asset, *Filename, Args).IsSuccessful();
	}
#endif
}

namespace UE::DreamSkill::Compiler
{
	bool PublishSet(const FCompiledSet& Set, const FString& Folder, bool bSave, UDreamSkillSet*& Out, TArray<FIssue>& Issues)
	{
		using namespace PublishPrivate;
		auto Reject = [&](const TCHAR* Code, FString Message)
		{
			Issues.Add(FIssue{ Set.SourceFile, { Code, MoveTemp(Message), {} } });
			return false;
		};

		static bool bPublishing = false;
		if (!IsInGameThread() || bPublishing)
		{
			return Reject(TEXT("DSK7100"), TEXT("Publish skill sets serially on the game thread."));
		}
		TGuardValue<bool> Guard(bPublishing, true);
		if (!ValidIdentity(Set))
		{
			return Reject(TEXT("DSK7101"), TEXT("Expected a set ID, relative .dsks source path and hexadecimal fingerprint."));
		}

		const FString Name = Set.SetId.ToString();
		const FString Path = Folder / Name;
		FString Filename;
		if (!Path.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) || Path.Len() >= NAME_SIZE
			|| Path.Contains(TEXT("\\")) || !FPackageName::IsValidLongPackageName(Path)
			|| FPackageName::GetShortName(Path) != Name || !FPackageName::IsValidObjectPath(Path + TEXT(".") + Name)
			|| !FPackageName::TryConvertLongPackageNameToFilename(Path, Filename, FPackageName::GetAssetPackageExtension()))
		{
			return Reject(TEXT("DSK7102"), FString::Printf(TEXT("Invalid skill set package '%s'. Use a folder below /Game."), *Path));
		}

		int32 Version = 1;
#if WITH_EDITOR
		UDreamSkillSet* Existing = nullptr;
		UPackage* Package = FindPackage(nullptr, *Path);
		const bool bOnDisk = IFileManager::Get().FileExists(*Filename) || FPackageName::DoesPackageExist(Path);
		if (Package && Package->IsDirty())
		{
			return Reject(TEXT("DSK7103"), Path + TEXT(" has unsaved changes."));
		}
		if (bOnDisk)
		{
			if (!Package || !Package->IsFullyLoaded())
			{
				Package = LoadPackage(nullptr, *Path, LOAD_Quiet | LOAD_NoWarn);
			}
			if (!Package || Package->ContainsMap() || !IFileManager::Get().FileExists(*Filename))
			{
				return Reject(TEXT("DSK7104"), Path + TEXT(" cannot be opened as a local skill set asset."));
			}
			Package->FullyLoad();
		}
		if (Package)
		{
			if (Package->IsDirty())
			{
				return Reject(TEXT("DSK7103"), Path + TEXT(" has unsaved changes."));
			}
			Existing = FindObject<UDreamSkillSet>(Package, *Name);
			TArray<UObject*> Roots;
			GetObjectsWithPackage(Package, Roots, EGetObjectsFlags::None);
			if (bOnDisk || !Roots.IsEmpty())
			{
				if (!bOnDisk || !Existing || !OwnedBy(*Existing, Set) || Roots.Num() != 1 || Roots[0] != Existing)
				{
					return Reject(TEXT("DSK7105"), Path + TEXT(" is not exclusively owned by this generated skill set and source."));
				}
				if (Existing->Version <= 0 || (Existing->Fingerprint != Set.Fingerprint && Existing->Version == MAX_int32))
				{
					return Reject(TEXT("DSK7106"), Path + TEXT(" has an invalid or exhausted revision number."));
				}
				Version = Existing->Version + (Existing->Fingerprint == Set.Fingerprint ? 0 : 1);
			}
		}
#endif

		TStrongObjectPtr<UDreamSkillSet> Candidate(NewObject<UDreamSkillSet>(GetTransientPackage(), NAME_None, RF_Transient));
		Prepare(Set, Version, *Candidate);
		FString Error;
		if (!Candidate->Validate(Error))
		{
			return Reject(TEXT("DSK7107"), MoveTemp(Error));
		}
		if (!bSave)
		{
			if (!AttachStages(Set, *Candidate, Issues)) { return false; }
			Out = Candidate.Get();
			return true;
		}
#if WITH_EDITOR
		if (Existing && Existing->Fingerprint == Set.Fingerprint)
		{
			if (!Existing->Validate(Error)) { return Reject(TEXT("DSK7107"), MoveTemp(Error)); }
			Out = Existing;
			return true;
		}
		if (bOnDisk && IFileManager::Get().IsReadOnly(*Filename))
		{
			return Reject(TEXT("DSK7108"), Filename + TEXT(" is read-only."));
		}
		if (!Package) { Package = CreatePackage(*Path); }
		if (!Package) { return Reject(TEXT("DSK7109"), TEXT("Cannot create ") + Path); }

		UDreamSkillSet* Asset = Existing ? Existing :
			NewObject<UDreamSkillSet>(Package, Set.SetId, RF_Public | RF_Standalone | RF_Transactional);
		if (!Existing)
		{
			FMetaData& Manifest = Package->GetMetaData();
			Manifest.SetValue(Asset, GeneratorKey, Generator);
			Manifest.SetValue(Asset, SetKey, *Name);
			Manifest.SetValue(Asset, SourceKey, *Set.SourceFile);
		}
		for (auto& Pair : Candidate->Skills)
		{
			auto* Child = NewObject<UDreamSkillAsset>(Asset);
			Child->Definition = MoveTemp(Pair.Value->Definition);
			Pair.Value = Child;
		}
		ExchangeRevision(*Asset, *Candidate);
		const bool bAttached = AttachStages(Set, *Asset, Issues);
		if (!bAttached || !Save(*Asset, Filename))
		{
			ExchangeRevision(*Asset, *Candidate);
			if (!Existing)
			{
				FMetaData& Manifest = Package->GetMetaData();
				Manifest.RemoveValue(Asset, GeneratorKey);
				Manifest.RemoveValue(Asset, SetKey);
				Manifest.RemoveValue(Asset, SourceKey);
				Asset->ClearFlags(RF_Public | RF_Standalone);
				Asset->SetFlags(RF_Transient);
				const FName Unique = MakeUniqueObjectName(GetTransientPackage(), Asset->GetClass());
				Asset->Rename(*Unique.ToString(), GetTransientPackage(), REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
			}
			Package->SetDirtyFlag(false);
			return bAttached ? Reject(TEXT("DSK7110"), TEXT("Cannot save ") + Filename) : false;
		}
		if (!Existing) { FAssetRegistryModule::AssetCreated(Asset); }
		Out = Asset;
		return true;
#else
		return Reject(TEXT("DSK7111"), TEXT("Saving generated skill sets requires an editor build."));
#endif
	}
}
