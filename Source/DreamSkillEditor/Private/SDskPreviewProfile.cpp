// Copyright DreamMoon. All Rights Reserved.

#include "SDskPreview.h"
#include "DskRigViewport.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Misc/Paths.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

namespace UE::DreamSkill::Editor
{
	namespace ProfileAssets
	{
		// Check the asset type before loading a path from a shared sidecar. Never instantiate a Blueprint.
		static UObject* Resolve(const FSoftObjectPath& Path, const UClass* Expected = nullptr)
		{
			if (Path.IsNull()) { return nullptr; }
			auto Allow = [Expected](const UClass* Type)
			{
				if (!Type) { return false; }
				if (Expected) { return Type->IsChildOf(Expected); }
				return Type->IsChildOf<UAnimSequence>() || Type->IsChildOf<UAnimMontage>() ||
					Type->IsChildOf<USoundBase>() || Type->IsChildOf<UNiagaraSystem>();
			};
			UObject* Asset = Path.ResolveObject();
			if (!Asset)
			{
				auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
				const FAssetData Data = Registry.GetAssetByObjectPath(Path);
				if (Data.IsValid() && Allow(Data.GetClass())) { Asset = Data.GetAsset(); }
			}
			return IsValid(Asset) && Allow(Asset->GetClass()) ? Asset : nullptr;
		}

		static bool Compatible(const USkeletalMesh* Mesh, const UAnimSequenceBase* Clip)
		{
			return Mesh && Mesh->GetSkeleton() && (!Clip || Clip->GetSkeleton() == Mesh->GetSkeleton());
		}
	}

	bool SDskPreview::RestoreProfile(FString& Error)
	{
		FDskPreviewProfile Next;
		FString Revision;
		if (!FDskPreviewProfile::Read(ProfileEntry, Next, Revision, Error)) { return false; }
		if (Revision.IsEmpty())
		{
			if (!ProfileRevision.IsEmpty()) { Error = TEXT("预览配置已在外部移除。"); return false; }
			ProfileStatus = INVTEXT("当前技能集尚未保存预览配置。");
			return true;
		}
		if (!ApplyProfile(MoveTemp(Next), Error)) { return false; }
		ProfileRevision = MoveTemp(Revision);
		ProfileStatus = FText::FromString(TEXT("已载入  ") + FPaths::GetCleanFilename(FDskPreviewProfile::Path(ProfileEntry)));
		return true;
	}

	bool SDskPreview::ApplyProfile(FDskPreviewProfile Next, FString& Error)
	{
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("AnimationData")))
		{
			Error = TEXT("恢复预览配置需要启用 Animation Data 和 Control Rig。"); return false;
		}

		// Resolve and validate the complete set before touching the user's current preview.
		using namespace ProfileAssets;
		auto* Mesh = Cast<USkeletalMesh>(Resolve(Next.Mesh, USkeletalMesh::StaticClass()));
		auto* Weapon = Cast<UStaticMesh>(Resolve(Next.Weapon, UStaticMesh::StaticClass()));
		auto* Stand = Cast<UAnimSequence>(Resolve(Next.ReferencePose, UAnimSequence::StaticClass()));
		auto* Target = Cast<USkeletalMesh>(Resolve(Next.Opponent, USkeletalMesh::StaticClass()));
		auto* Idle = Cast<UAnimSequence>(Resolve(Next.Idle, UAnimSequence::StaticClass()));
		auto* Hit = Cast<UAnimSequence>(Resolve(Next.Flinch, UAnimSequence::StaticClass()));
		if (!Mesh || !Mesh->GetSkeleton() || (!Next.Weapon.IsNull() && !Weapon) ||
			(!Next.ReferencePose.IsNull() && (!Stand || Stand->IsValidAdditive() || !Compatible(Mesh, Stand))) ||
			(!Next.Opponent.IsNull() && (!Target || !Target->GetSkeleton())) ||
			(!Next.Idle.IsNull() && (!Idle || !Compatible(Target ? Target : Mesh, Idle))) ||
			(!Next.Flinch.IsNull() && (!Hit || !Compatible(Target ? Target : Mesh, Hit))))
		{
			Error = TEXT("角色、武器或对手资源缺失或骨架不兼容，请检查  ") + FDskPreviewProfile::Path(ProfileEntry);
			return false;
		}
		if (Weapon && !Mesh->FindSocket(Next.Socket) && Mesh->GetRefSkeleton().FindBoneIndex(Next.Socket) == INDEX_NONE)
		{
			Error = TEXT("找不到武器挂点  ") + Next.Socket.ToString(); return false;
		}
		TMap<FName, TStrongObjectPtr<UObject>> Loaded;
		for (const auto& Item : Next.Resources)
		{
			UObject* Asset = Resolve(Item.Value);
			if (!Asset || !Compatible(Mesh, Cast<UAnimSequenceBase>(Asset)))
			{
				Error = TEXT("无法绑定预览资源  ") + Item.Key.ToString() + TEXT("  ·  ") + Item.Value.ToString();
				return false;
			}
			Loaded.Add(Item.Key, TStrongObjectPtr<UObject>(Asset));
		}

		Profile = MoveTemp(Next);
		Resources = MoveTemp(Loaded);
		StageCamera.SetMeshToActor(Profile.MeshToActor);
		for (auto& P : Arena->Partners)
		{
			P.Mesh.Reset();
			P.Idle.Reset();
			P.Flinch.Reset();
		}
		Arena->Defaults(Target, Idle, Hit);
		// A provider sees the new body and grip as one outfit, never a mixed loadout.
		SetMesh(Mesh, false);
		ReferencePose.Reset(Stand);
		SetWeapon(Weapon, false);
		Sample(TimeMs);
		if (Stand && !bFollowCamera && !Arena->bEnabled && !Rig->Enabled()) { FrontView(); }
		Message = FText::GetEmpty();
		return true;
	}

	bool SDskPreview::SnapshotProfile(FDskPreviewProfile& Next, FString& Error) const
	{
		Error.Reset();
		auto* Body = PreviewBody();
		auto* Mesh = Body ? Cast<USkeletalMesh>(Body->GetSkinnedAsset()) : nullptr;
		if (!Mesh || !Mesh->GetSkeleton()) { Error = TEXT("请先选择带骨架的预览网格。"); return false; }
		if (PreviewWeapon() && !Body->DoesSocketExist(Profile.Socket))
		{
			Error = TEXT("找不到武器挂点  ") + Profile.Socket.ToString(); return false;
		}
		const auto& P = Arena->Partners[Arena->Active];
		auto* Target = P.Mesh ? P.Mesh.Get() : Arena->DefaultMesh();
		auto* Idle = P.Idle ? P.Idle.Get() : Arena->DefaultIdle();
		auto* Hit = P.Flinch ? P.Flinch.Get() : Arena->DefaultFlinch();
		if (!ProfileAssets::Compatible(Target ? Target : Mesh, Idle) || !ProfileAssets::Compatible(Target ? Target : Mesh, Hit))
		{
			Error = TEXT("对手和待机、受击序列的骨架不兼容。"); return false;
		}

		Next = Profile;
		Next.Mesh = FSoftObjectPath(Mesh);
		Next.ReferencePose = ReferencePose ? FSoftObjectPath(ReferencePose.Get()) : FSoftObjectPath();
		Next.Weapon = PreviewWeapon() ? FSoftObjectPath(PreviewWeapon()->GetStaticMesh().Get()) : FSoftObjectPath();
		Next.Opponent = FSoftObjectPath(Target);
		Next.Idle = FSoftObjectPath(Idle);
		Next.Flinch = FSoftObjectPath(Hit);
		Next.Resources.Reset();
		for (const auto& Item : Resources)
		{
			if (!Item.Value || !ProfileAssets::Compatible(Mesh, Cast<UAnimSequenceBase>(Item.Value.Get())))
			{
				Error = TEXT("预览资源骨架不兼容  ") + Item.Key.ToString(); return false;
			}
			Next.Resources.Add(Item.Key, FSoftObjectPath(Item.Value.Get()));
		}
		return true;
	}

	bool SDskPreview::CreateSharedProfile(const FString& Id, FString& Error)
	{
		FDskPreviewProfile Snapshot;
		if (!SnapshotProfile(Snapshot, Error) || !Snapshot.CreateShared(ProfileEntry, Id, Error)) { return false; }
		ProfileStatus = FText::FromString(TEXT("已创建  ") + Id + TEXT(".preview.json    ·    在「公共配置」中选择后生效。"));
		return true;
	}

	bool SDskPreview::InheritProfile(const FString& File, bool bKeepCurrent, FString& Error)
	{
		FDskPreviewProfile Next;
		if (!FDskPreviewProfile::FromBase(ProfileEntry, File, Next, Error)) { return false; }
		if (bKeepCurrent)
		{
			FDskPreviewProfile CurrentValues;
			if (!SnapshotProfile(CurrentValues, Error)) { return false; }
			CurrentValues.Ancestors = MoveTemp(Next.Ancestors);
			CurrentValues.Dependencies = MoveTemp(Next.Dependencies);
			Profile = MoveTemp(CurrentValues);
		}
		else if (!ApplyProfile(MoveTemp(Next), Error)) { return false; }
		ProfileStatus = INVTEXT("已选择公共配置。保存预览配置后只写入差异。");
		return true;
	}

	bool SDskPreview::ResetResource(FName Key, FGuid Id, FString& Error)
	{
		FDskPreviewProfile Base;
		if (!FDskPreviewProfile::FromBase(ProfileEntry, Profile.BaseFile(), Base, Error)) { return false; }
		if (!Profile.Ancestors.OrderIndependentCompareEqual(Base.Ancestors))
		{
			Error = TEXT("公共配置已变化，请重新载入。");
			return false;
		}
		const FSoftObjectPath Path = Base.Resources.FindRef(Key);
		UObject* Asset = ProfileAssets::Resolve(Path);
		if (!Path.IsNull() && !Asset) { Error = TEXT("无法载入公共配置中的资源  ") + Key.ToString(); return false; }
		return BindAsset(Id, Asset, Error);
	}

	bool SDskPreview::SaveProfile(FString& Error)
	{
		FDskPreviewProfile Next;
		if (!SnapshotProfile(Next, Error) || !Next.Write(ProfileEntry, ProfileRevision, Error)) { return false; }
		Profile = MoveTemp(Next);
		StageCamera.SetMeshToActor(Profile.MeshToActor);
		ProfileStatus = FText::FromString(Error.IsEmpty()
			? TEXT("已保存  ") + FPaths::GetCleanFilename(FDskPreviewProfile::Path(ProfileEntry)) : Error);
		return true;
	}
}
