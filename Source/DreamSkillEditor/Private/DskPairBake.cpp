// Copyright DreamMoon. All Rights Reserved.

#include "DskPairPose.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/FeedbackContext.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Editor::PairBake
{
	struct FTrack
	{
		TArray<FVector3f> Positions, Scales;
		TArray<FQuat4f> Rotations;

		void Add(const FTransform& Local)
		{
			Positions.Add(FVector3f(Local.GetTranslation()));
			Scales.Add(FVector3f(Local.GetScale3D()));
			FQuat4f Rotation(Local.GetRotation());
			if (!Rotations.IsEmpty()) { Rotation.EnforceShortestArcWith(Rotations.Last()); }
			Rotations.Add(Rotation);
		}
	};

	struct FTake
	{
		TStrongObjectPtr<UPoseableMeshComponent> Body{NewObject<UPoseableMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient)};
		TStrongObjectPtr<UAnimSequence> Asset{NewObject<UAnimSequence>(GetTransientPackage(), NAME_None, RF_Transient)};
		TArray<FTrack> Tracks;
		FString Path, Filename;

		bool Prepare(const FDskPairSource& Input, const FString& Folder, const FString& Name, int32 Frames, FString& Error)
		{
			if (!IsValid(Input.Mesh) || !Input.Mesh->GetSkeleton())
			{
				Error = TEXT("请先设置双方的骨骼网格。");
				return false;
			}
			const int32 Count = Input.Mesh->GetRefSkeleton().GetRawBoneNum();
			if (Count <= 0 || int64(Count) * (Frames + 1) > 1024 * 1024)
			{
				Error = TEXT("骨架为空或单侧烘焙超出 1048576 个变换键的内存预算。");
				return false;
			}
			Tracks.SetNum(Count);
			if (Folder.IsEmpty()) { return true; }
			Path = Folder / Name;
			if (!Path.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) || Path.Len() >= NAME_SIZE ||
				!FPackageName::IsValidLongPackageName(Path) ||
				!FPackageName::TryConvertLongPackageNameToFilename(Path, Filename, FPackageName::GetAssetPackageExtension()) ||
				!FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Filename), FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir())))
			{
				Error = TEXT("请选择项目 Content 下有效的 /Game/ 资产目录。");
				return false;
			}
			return Available(Error);
		}

		bool Available(FString& Error) const
		{
			if (FindPackage(nullptr, *Path) || FPackageName::DoesPackageExist(Path) || FPaths::FileExists(Filename))
			{
				Error = TEXT("已有同名资产，未覆盖 ") + Path;
				return false;
			}
			return true;
		}

		bool Capture(const FDskPairSource& Input, FString& Error)
		{
			for (int32 I = 0; I < Tracks.Num(); ++I)
			{
				const auto& Local = Body->BoneSpaceTransforms[I];
				if (!Local.IsValid()) { Error = TEXT("骨骼采样无效，烘焙已中止。"); return false; }
				// Shared travel is applied to both actors by PairMotion. Bake in place to avoid applying it twice.
				Tracks[I].Add(I == 0 ? Input.Mesh->GetRefSkeleton().GetRefBonePose()[0] : Local);
			}
			return true;
		}

		bool Build(const FDreamSkillAction& Action, const FDskPairSource& Input, int32 Frames, FString& Error)
		{
			Asset->SetSkeleton(Input.Mesh->GetSkeleton());
			Asset->SetPreviewMesh(Input.Mesh, false);
			auto& Controller = Asset->GetController();
			Controller.InitializeModel();
			{
				IAnimationDataController::FScopedBracket Bracket(Controller, INVTEXT("双人交互骨骼烘焙"), false);
				const auto Rate = Action.DurationMs % 10 == 0 ? FFrameRate(100, 1) : FFrameRate(Frames * 1000, Action.DurationMs);
				Controller.SetFrameRate(Rate, false);
				Controller.SetNumberOfFrames(FFrameNumber(Frames), false);
				const auto& Ref = Input.Mesh->GetRefSkeleton();
				for (int32 I = 0; I < Tracks.Num(); ++I)
				{
					const auto& Keys = Tracks[I];
					const FName Bone = Ref.GetBoneName(I);
					if (!Controller.AddBoneCurve(Bone, false) ||
						!Controller.SetBoneTrackKeys(Bone, Keys.Positions, Keys.Rotations, Keys.Scales, false))
					{
						Error = TEXT("无法写入本地骨骼轨道 ") + Bone.ToString();
						return false;
					}
				}
				Controller.NotifyPopulated();
			}
			Tracks.Reset();
			Asset->InitializeNotifyTrack();
			for (const FName Name : {FName(TEXT("Align")), FName(TEXT("Contact")), FName(TEXT("Commit")), FName(TEXT("Release"))})
			{
				auto& Marker = Asset->AuthoredSyncMarkers.AddDefaulted_GetRef();
				Marker.MarkerName = Name;
				Marker.Time = Action.Markers.FindChecked(Name) / 1000.f;
				Marker.TrackIndex = 0;
			}
			Asset->RefreshCacheData();
			if (!Asset->GetDataModel() || Asset->GetDataModel()->GetNumberOfKeys() != Frames + 1 ||
				!FMath::IsNearlyEqual(Asset->GetPlayLength(), Action.DurationMs / 1000.f, 0.0001f))
			{
				Error = TEXT("生成序列的时长或采样数与动作不一致。");
				return false;
			}
			return true;
		}

		// Recompose the actual authored keys. Do not reuse the requested IK goal as the achieved point.
		FTransform Read(const FDskPairSource& Input, FName Bone, int32 Frame) const
		{
			const auto& Ref = Input.Mesh->GetRefSkeleton();
			FTransform Pose = FTransform::Identity;
			for (int32 I = Ref.FindBoneIndex(Bone); I != INDEX_NONE; I = Ref.GetParentIndex(I))
			{
				Pose *= Asset->GetDataModel()->GetBoneTrackTransform(Ref.GetBoneName(I), FFrameNumber(Frame));
			}
			return Pose * Input.World;
		}

		bool Save(const FDreamSkillAction& Action, const FDskPairSource& Input, const FTake& Other, FName Role, FName Pose, FString& Error)
		{
			if (!Available(Error)) { return false; }
			UPackage* Package = CreatePackage(*Path);
			const FString Name = FPackageName::GetLongPackageAssetName(Path);
			if (!Package || !Asset->Rename(*Name, Package, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty))
			{
				Error = TEXT("未能创建新动画包 ") + Path;
				return false;
			}
			Asset->ClearFlags(RF_Transient);
			Asset->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
			auto& Meta = Package->GetMetaData();
			auto Set = [&](const TCHAR* Key, const FString& Value) { Meta.SetValue(Asset.Get(), Key, *Value); };
			Set(TEXT("DreamSkill.Generator"), TEXT("PairPose/1"));
			Set(TEXT("DreamSkill.Source"), Action.Transitions.IsEmpty() ? Action.Id.ToString() : Action.Transitions[0].SourceFile);
			Set(TEXT("DreamSkill.Action"), Action.Id.ToString());
			Set(TEXT("DreamSkill.ActionGuid"), Action.StableId.ToString());
			Set(TEXT("DreamSkill.Effect"), Action.Pair.Effect.ToString());
			Set(TEXT("DreamSkill.Role"), Role.ToString());
			Set(TEXT("DreamSkill.Pose"), Pose.ToString());
			Set(TEXT("DreamSkill.Partner"), Other.Path);
			Set(TEXT("DreamSkill.Mesh"), Input.Mesh->GetPathName());
			Set(TEXT("DreamSkill.Base"), Input.Sequence ? Input.Sequence->GetPathName() : TEXT("ReferencePose"));
			Set(TEXT("DreamSkill.AlignWorld"), Input.World.ToString());
			Set(TEXT("DreamSkill.ContactBones"), Action.Pair.FromBone.ToString() + TEXT(" -> ") + Action.Pair.ToBone.ToString());
			Set(TEXT("DreamSkill.TravelCm"), FString::SanitizeFloat(Action.Pair.TravelCm));
			FSavePackageArgs Args;
			Args.TopLevelFlags = RF_Public | RF_Standalone;
			Args.SaveFlags = SAVE_NoError;
			Args.Error = GWarn;
			Args.bSlowTask = false;
			if (FPaths::FileExists(Filename) || !UPackage::Save(Package, Asset.Get(), *Filename, Args).IsSuccessful())
			{
				Asset->ClearFlags(RF_Public | RF_Standalone);
				Asset->SetFlags(RF_Transient);
				Package->SetDirtyFlag(false);
				Error = TEXT("保存失败，目标为 ") + Path;
				return false;
			}
			FAssetRegistryModule::AssetCreated(Asset.Get());
			return true;
		}
	};
}

namespace UE::DreamSkill::Editor
{
	bool BakePairPose(const FDreamSkillAction& Action, const FDskPairSource& A, const FDskPairSource& B,
		const FString& Folder, FString& Summary, FString& Error, FDskPairBake* Out)
	{
		Error.Reset();
		Summary.Reset();
		if (Out) { *Out = {}; }
		if (!Action.Pair.bEnabled) { Error = TEXT("当前动作没有配对声明。"); return false; }
		if (!Action.Pair.Validate(Action, Error)) { return false; }
		const int32 Frames = int32((int64(Action.DurationMs) + 9) / 10);
		const FString Tag = TEXT("_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		PairBake::FTake Hero, Partner;
		if (!Hero.Prepare(A, Folder, TEXT("AS_") + Action.Pair.InitiatorPose.ToString() + TEXT("_A") + Tag, Frames, Error)
			|| !Partner.Prepare(B, Folder, TEXT("AS_") + Action.Pair.ReceiverPose.ToString() + TEXT("_B") + Tag, Frames, Error)) { return false; }
		const int32 Contact = Action.Markers.FindChecked(TEXT("Contact")), Commit = Action.Markers.FindChecked(TEXT("Commit"));
		TArray<int32> ContactFrames;
		FQuat Grip = FQuat::Identity;
		for (int32 I = 0; I <= Frames; ++I)
		{
			const int32 At = int32((int64(I) * Action.DurationMs + Frames / 2) / Frames);
			FDskPairResult Sample;
			if (!SamplePairPose(Action, At, A, B, *Hero.Body, *Partner.Body, Sample, Error)
				|| !Hero.Capture(A, Error) || !Partner.Capture(B, Error)) { return false; }
			if (At >= Contact && At <= Commit)
			{
				if (ContactFrames.IsEmpty())
				{
					const int32 Bone = B.Mesh->GetRefSkeleton().FindBoneIndex(Action.Pair.ToBone);
					const auto Target = Partner.Body->GetComponentSpaceTransforms()[Bone] * B.World;
					Grip = Target.GetRotation().Inverse() * Sample.To.GetRotation();
				}
				ContactFrames.Add(I);
			}
		}
		if (ContactFrames.IsEmpty()) { Error = TEXT("接触区间短于烘焙采样间隔，未捕获接触帧。"); return false; }
		if (!Hero.Build(Action, A, Frames, Error) || !Partner.Build(Action, B, Frames, Error)) { return false; }
		UObject* Sequences[] = {Hero.Asset.Get(), Partner.Asset.Get()};
		FAssetCompilingManager::Get().FinishCompilationForObjects(Sequences);
		FDskPairBake Result{Hero.Asset.Get(), Partner.Asset.Get()};
		for (const int32 Frame : ContactFrames)
		{
			const FTransform From = Hero.Read(A, Action.Pair.FromBone, Frame), To = Partner.Read(B, Action.Pair.ToBone, Frame);
			if (!From.IsValid() || !To.IsValid()) { Error = TEXT("烘焙后读回的接触骨骼无效。"); return false; }
			const double Angle = From.GetRotation().AngularDistance((To.GetRotation() * Grip).GetNormalized());
			Result.PeakAngleDeg = FMath::Max(Result.PeakAngleDeg, float(FMath::RadiansToDegrees(Angle)));
			Result.PeakDistanceCm = FMath::Max(Result.PeakDistanceCm, float(FVector::Distance(From.GetLocation(), To.GetLocation())));
		}
		if (!Folder.IsEmpty())
		{
			if (!Hero.Save(Action, A, Partner, Action.Pair.Initiator, Action.Pair.InitiatorPose, Error)) { return false; }
			if (!Partner.Save(Action, B, Hero, Action.Pair.Receiver, Action.Pair.ReceiverPose, Error))
			{
				Error += TEXT("。已保存的发起者动画位于 ") + Hero.Path;
				return false;
			}
		}
		Summary = FString::Printf(TEXT("%s · %d 帧 · 接触峰值 %.2f cm / %.2f°"), Folder.IsEmpty() ? TEXT("内存烘焙") : TEXT("已保存双人动画"),
			Frames, Result.PeakDistanceCm, Result.PeakAngleDeg);
		if (!Folder.IsEmpty()) { Summary += TEXT("\n") + Hero.Path + TEXT("\n") + Partner.Path; }
		if (Out) { *Out = Result; }
		return true;
	}
}
