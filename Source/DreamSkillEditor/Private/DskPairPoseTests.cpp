// Copyright DreamMoon. All Rights Reserved.

#include "DskPairPose.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskPoseLayers.h"
#include "DskWorkspace.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "AssetCompilingManager.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Editor::PairTests
{
	struct FFixture
	{
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		FWorkspace Doc;
		FDskPairSource Hero, Partner;
		TStrongObjectPtr<UPoseableMeshComponent> A{NewObject<UPoseableMeshComponent>()}, B{NewObject<UPoseableMeshComponent>()};

		~FFixture()
		{
			if (Mount) { FPackageName::UnRegisterMountPoint(Mount); }
		}

		bool Load(FAutomationTestBase& Test)
		{
			FString Error;
			const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
			if (!Test.TestTrue(TEXT("Paired examples compile"), Plugin && Doc.Open(Plugin->GetBaseDir() / TEXT("Examples/Paired/Paired.dsks"), Error)
				&& Doc.Valid() && Doc.FindAction(TEXT("Moon.PairUp")) && Doc.FindAction(TEXT("Chase.PairUp"))
				&& Doc.FindAction(TEXT("Rescue.PairUp")))) { return false; }
			const FString Root = TEXT("/Game/Characters/");
			if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
			{
				const auto Path = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
				if (!Test.TestTrue(TEXT("UE template characters available"), FPaths::DirectoryExists(Path))) { return false; }
				Mount = FPackageName::RegisterMountPoint(Root, Path);
				if (!Mount) { Test.AddError(TEXT("Cannot mount UE mannequin templates.")); return false; }
			}
			Hero.Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
			Partner.Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple"));
			Hero.Sequence = Partner.Sequence = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle"));
			if (!Test.TestTrue(TEXT("Manny, Quinn and MM_Idle available"), Hero.Mesh && Partner.Mesh && Hero.Sequence)) { return false; }
			UObject* Assets[] = {Hero.Mesh, Partner.Mesh, Hero.Sequence};
			FAssetCompilingManager::Get().FinishCompilationForObjects(Assets);
			Hero.World = FTransform(FRotator(0, -90, 0), FVector::ZeroVector);
			Partner.World = FTransform(FRotator(0, 90, 0), FVector::ZeroVector);
			return true;
		}

		const FDreamSkillAction& Stage(FName Name)
		{
			const auto& Action = *Doc.FindAction(Name);
			Partner.World.SetLocation(FVector(Action.Pair.DistanceCm, 0, 0));
			return Action;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPairContact, "DreamSkill.Editor.PairPose.MannequinContact",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FPairContact::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Load(*this)) { return false; }
		FString Error;
		for (const TCHAR* State : {TEXT("Moon.PairUp"), TEXT("Chase.PairUp"), TEXT("Rescue.PairUp")})
		{
			const auto& Action = F.Stage(State);
			const int32 Contact = Action.Markers.FindChecked(TEXT("Contact")), Commit = Action.Markers.FindChecked(TEXT("Commit"));
			const int32 Hand = F.Hero.Mesh->GetRefSkeleton().FindBoneIndex(Action.Pair.FromBone);
			const int32 Target = F.Partner.Mesh->GetRefSkeleton().FindBoneIndex(Action.Pair.ToBone);
			const int32 HeadA = F.Hero.Mesh->GetRefSkeleton().FindBoneIndex(TEXT("head"));
			const int32 HeadB = F.Partner.Mesh->GetRefSkeleton().FindBoneIndex(TEXT("head"));
			if (!TestTrue(TEXT("Contact and head bones exist"), Hand > 0 && Target > 0 && HeadA > 0 && HeadB > 0)) { return false; }
			float PeakDistance = 0, PeakAngle = 0;
			double HeadGap = MAX_dbl;
			FDskPairResult Start, Frame;
			for (int32 I = 0; I <= 20; ++I)
			{
				const int32 Time = Contact + (Commit - Contact) * I / 20;
				if (!SamplePairPose(Action, Time, F.Hero, F.Partner, *F.A, *F.B, Frame, Error)) { AddError(Error); return false; }
				if (I == 0) { Start = Frame; }
				const auto Palm = F.A->GetComponentSpaceTransforms()[Hand] * F.Hero.World;
				const auto Seat = F.B->GetComponentSpaceTransforms()[Target] * F.Partner.World;
				HeadGap = FMath::Min(HeadGap, FVector::Distance((F.A->GetComponentSpaceTransforms()[HeadA] * F.Hero.World).GetLocation(),
					(F.B->GetComponentSpaceTransforms()[HeadB] * F.Partner.World).GetLocation()));
				const float Measured = float(FVector::Distance(Palm.GetLocation(), Seat.GetLocation()));
				TestTrue(TEXT("Report measured component-space transforms in the scene"), Palm.Equals(Frame.From, .001)
					&& Seat.GetLocation().Equals(Frame.To.GetLocation(), .001) && FMath::IsNearlyEqual(Frame.DistanceCm, Measured, .001f));
				PeakDistance = FMath::Max(PeakDistance, Measured);
				PeakAngle = FMath::Max(PeakAngle, Frame.AngleDeg);
			}
			AddInfo(FString::Printf(TEXT("%s 21 contact samples, peak %.4f cm / %.4f degrees, min head gap %.2f cm"),
				State, PeakDistance, PeakAngle, HeadGap));
			TestTrue(TEXT("Mannequin head centers remain separated"), HeadGap >= 24.);
			TestTrue(TEXT("Contact envelope within the sample target"), PeakDistance <= 5 && PeakAngle <= 5 && Frame.Weight == 1);
			TestTrue(TEXT("Travel moves both actors once from contact to commit"),
				(Frame.HeroRoot - Start.HeroRoot).Equals(FVector(-Action.Pair.TravelCm, 0, 0), .01)
				&& (Frame.PartnerRoot - Start.PartnerRoot).Equals(FVector(-Action.Pair.TravelCm, 0, 0), .01));
			FDskPairResult Held;
			TestTrue(TEXT("Hold hero without following the partner"), SamplePairPose(Action, Commit, F.Hero, F.Partner, *F.A, *F.B,
				Held, Error, Contact, Commit) && Held.From.Equals(Start.From, .001) && Held.To.Equals(Frame.To, .001));
			TestTrue(TEXT("Scrub back without drift"), SamplePairPose(Action, Contact, F.Hero, F.Partner, *F.A, *F.B, Held, Error)
				&& Held.From.Equals(Start.From, .001) && Held.To.Equals(Start.To, .001));
		}
		auto Action = F.Stage(TEXT("Moon.PairUp"));
		FDskPairResult Far;
		F.Hero.Sequence = F.Partner.Sequence = nullptr;
		F.Partner.World.SetLocation(FVector(300, 0, 0));
		TestTrue(TEXT("An unreachable target produces actual residual error without stretching"),
			SamplePairPose(Action, 450, F.Hero, F.Partner, *F.A, *F.B, Far, Error) && !Far.bReachable && Far.DistanceCm > 100);
		Action.Pair.FromBone = TEXT("missing_hand");
		TestTrue(TEXT("Missing critical attachment diagnosed"), !SamplePairPose(Action, 450, F.Hero, F.Partner, *F.A, *F.B, Far, Error)
			&& !Error.IsEmpty());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPairBakeReadback, "DreamSkill.Editor.PairPose.TransientBake",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FPairBakeReadback::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Load(*this)) { return false; }
		const auto& Action = F.Stage(TEXT("Chase.PairUp"));
		const auto* Original = F.Hero.Sequence;
		const auto Markers = Original->AuthoredSyncMarkers;
		const auto Keys = Original->GetDataModel()->GetNumberOfKeys();
		const bool bDirty = Original->GetPackage()->IsDirty();
		FString Summary, Error;
		FDskPairBake Result;
		TestTrue(TEXT("Reject writes outside project assets"), !BakePairPose(Action, F.Hero, F.Partner, TEXT("/Engine/Private"),
			Summary, Error, &Result) && !Error.IsEmpty() && !Result.Initiator);
		if (!BakePairPose(Action, F.Hero, F.Partner, {}, Summary, Error, &Result)) { AddError(Error); return false; }
		AddInfo(Summary);
		if (!TestTrue(TEXT("Two distinct transient sequences"), Result.Initiator && Result.Receiver && Result.Initiator != Result.Receiver
			&& Result.Initiator != Original && Result.Receiver != Original)) { return false; }
		for (const auto* Clip : {Result.Initiator, Result.Receiver})
		{
			TestTrue(TEXT("In-place tracks, duration and marker count"), Clip->HasAnyFlags(RF_Transient)
				&& Clip->GetPackage() == GetTransientPackage() && Clip->GetDataModel()->GetNumberOfKeys() == 126
				&& Clip->GetDataModel()->IsValidBoneTrackName(TEXT("hand_r")) && Clip->AuthoredSyncMarkers.Num() == 4);
			for (const auto& Marker : Clip->AuthoredSyncMarkers)
			{
				const int32* Expected = Action.Markers.Find(Marker.MarkerName);
				TestTrue(TEXT("Marker agrees with session"), Expected && FMath::RoundToInt(Marker.Time * 1000) == *Expected);
			}
			const auto* Model = Clip->GetDataModel();
			TestTrue(TEXT("Travel stays with runtime motion"),
				Model->GetBoneTrackTransform(TEXT("root"), FFrameNumber(0)).Equals(Model->GetBoneTrackTransform(TEXT("root"), FFrameNumber(64)), .001));
		}
		TestTrue(TEXT("Read back both authored contact tracks"), Result.PeakDistanceCm <= 5 && Result.PeakAngleDeg <= 5);
		TestTrue(TEXT("Base clip unchanged"), Original->AuthoredSyncMarkers == Markers && Original->GetDataModel()->GetNumberOfKeys() == Keys
			&& Original->GetPackage()->IsDirty() == bDirty);
		return !HasAnyErrors();
	}

	static bool ReviewFolder(FAutomationTestBase& Test, FString& Folder, TArray<FString>& Files)
	{
		Folder.RemoveFromEnd(TEXT("/"));
		FString Physical;
		if (!Folder.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) || !FPackageName::IsValidLongPackageName(Folder)
			|| !FPackageName::TryConvertLongPackageNameToFilename(Folder, Physical)
			|| !FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Physical), FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir())))
		{
			Test.AddError(TEXT("Expected a dedicated /Game/ subfolder in project Content."));
			return false;
		}
		IFileManager::Get().FindFiles(Files, *(Physical / TEXT("*.uasset")), true, false);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPairSave, "DreamSkillPair.Bake.Save",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FPairSave::RunTest(const FString&)
	{
		FString Folder;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-DreamSkillPairSave="), Folder)) { return true; }
		TArray<FString> Files;
		if (!ReviewFolder(*this, Folder, Files) || !TestTrue(TEXT("Choose a new review folder"), Files.IsEmpty())) { return false; }
		FFixture F;
		if (!F.Load(*this)) { return false; }
		for (const TCHAR* State : {TEXT("Moon.PairUp"), TEXT("Chase.PairUp"), TEXT("Rescue.PairUp")})
		{
			const auto& Action = F.Stage(State);
			FString Summary, Error;
			if (!BakePairPose(Action, F.Hero, F.Partner, Folder, Summary, Error)) { AddError(Error); return false; }
			AddInfo(Summary);
		}
		return ReviewFolder(*this, Folder, Files) && TestTrue(TEXT("Exactly three pairs saved"), Files.Num() == 6);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPairRead, "DreamSkillPair.Bake.Read",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FPairRead::RunTest(const FString&)
	{
		FString Folder;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-DreamSkillPairRead="), Folder)) { return true; }
		TArray<FString> Files;
		if (!ReviewFolder(*this, Folder, Files) || !TestTrue(TEXT("Six saved animation assets"), Files.Num() == 6)) { return false; }
		FFixture F;
		if (!F.Load(*this)) { return false; }
		for (const TCHAR* State : {TEXT("Moon.PairUp"), TEXT("Chase.PairUp"), TEXT("Rescue.PairUp")})
		{
			const auto& Action = F.Stage(State);
			const auto& Pair = Action.Pair;
			UAnimSequence* Clips[2] = {};
			FString Group;
			for (int32 I = 0; I < 2; ++I)
			{
				const auto& Input = I ? F.Partner : F.Hero;
				const FName Pose = I ? Pair.ReceiverPose : Pair.InitiatorPose;
				const FString Prefix = TEXT("AS_") + Pose.ToString() + (I ? TEXT("_B_") : TEXT("_A_"));
				const auto* File = Files.FindByPredicate([&](const FString& Value) { return Value.StartsWith(Prefix); });
				if (!TestNotNull(*Prefix, File)) { return false; }
				const FString Name = FPaths::GetBaseFilename(*File), Tag = Name.Mid(Prefix.Len());
				FGuid Id;
				if (!TestTrue(TEXT("Unique paired take suffix"), FGuid::ParseExact(Tag, EGuidFormats::Digits, Id)
					&& Id.IsValid() && (!I || Tag == Group))) { return false; }
				Group = Tag;
				const FString ObjectPath = Folder / Name + TEXT(".") + Name;
				auto* Clip = LoadObject<UAnimSequence>(nullptr, *ObjectPath);
				if (!TestNotNull(*ObjectPath, Clip)) { return false; }
				Clips[I] = Clip;
				auto& Meta = Clip->GetPackage()->GetMetaData();
				FString Slot, ActionName;
				FString(State).Split(TEXT("."), &Slot, &ActionName);
				const FString Source = F.Doc.Set().Slots.FindChecked(FName(*Slot)).SkillId.ToString() + TEXT(".dsk");
				TestTrue(TEXT("Saved provenance matches the original sample"),
					Meta.GetValue(Clip, TEXT("DreamSkill.Generator")) == TEXT("PairPose/1")
					&& Meta.GetValue(Clip, TEXT("DreamSkill.Source")) == Source
					&& Meta.GetValue(Clip, TEXT("DreamSkill.ActionGuid")) == Action.StableId.ToString()
					&& Meta.GetValue(Clip, TEXT("DreamSkill.Role")) == (I ? Pair.Receiver : Pair.Initiator).ToString()
					&& Meta.GetValue(Clip, TEXT("DreamSkill.Pose")) == Pose.ToString()
					&& Meta.GetValue(Clip, TEXT("DreamSkill.Mesh")) == Input.Mesh->GetPathName()
					&& Meta.GetValue(Clip, TEXT("DreamSkill.Base")) == Input.Sequence->GetPathName());
				TestTrue(TEXT("Same skeleton, hands, spine and sequence length"), Clip->GetSkeleton() == Input.Mesh->GetSkeleton()
					&& Clip->GetDataModel() && Clip->GetDataModel()->IsValidBoneTrackName(I ? Pair.ToBone : Pair.FromBone)
					&& Clip->GetDataModel()->IsValidBoneTrackName(TEXT("pelvis"))
					&& FMath::RoundToInt(Clip->GetPlayLength() * 1000) == Action.DurationMs && Clip->AuthoredSyncMarkers.Num() == 4);
				for (const auto& Marker : Action.Markers)
				{
					TestTrue(TEXT("Synchronized marker time"), Clip->AuthoredSyncMarkers.ContainsByPredicate([&](const auto& Item)
					{
						return Item.MarkerName == Marker.Key && FMath::RoundToInt(Item.Time * 1000) == Marker.Value;
					}));
				}
			}
			for (int32 I = 0; I < 2; ++I)
			{
				TestTrue(TEXT("Saved partner package is reciprocal"), Clips[I]->GetPackage()->GetMetaData()
					.GetValue(Clips[I], TEXT("DreamSkill.Partner")) == Clips[1-I]->GetPackage()->GetName());
			}
			UObject* Loaded[] = {Clips[0], Clips[1]};
			FAssetCompilingManager::Get().FinishCompilationForObjects(Loaded);
			const int32 Start = Action.Markers.FindChecked(TEXT("Contact")), End = Action.Markers.FindChecked(TEXT("Commit"));
			const int32 FromBone = F.Hero.Mesh->GetRefSkeleton().FindBoneIndex(Pair.FromBone);
			const int32 ToBone = F.Partner.Mesh->GetRefSkeleton().FindBoneIndex(Pair.ToBone);
			FString Error;
			FDskPairResult Contact;
			if (!SamplePairPose(Action, Start, F.Hero, F.Partner, *F.A, *F.B, Contact, Error)) { AddError(Error); return false; }
			const FQuat Grip = (F.B->GetComponentSpaceTransforms()[ToBone] * F.Partner.World).GetRotation().Inverse() * Contact.To.GetRotation();
			double Distance = 0, Angle = 0;
			for (int32 Step = 0; Step <= 20; ++Step)
			{
				const int32 At = Start + Step * (End - Start) / 20;
				for (int32 I = 0; I < 2; ++I)
				{
					FDskPoseLayer Layer;
					Layer.Sequence = Clips[I];
					Layer.Layer.Channel = TEXT("Body");
					Layer.Layer.Sync = EDreamSkillSync::Normalized;
					Layer.Layer.EndMs = Action.DurationMs;
					if (!SamplePoseLayers(I ? *F.B : *F.A, At, MakeArrayView(&Layer, 1), Error)) { AddError(Error); return false; }
				}
				const FTransform From = F.A->GetComponentSpaceTransforms()[FromBone] * F.Hero.World;
				const FTransform To = F.B->GetComponentSpaceTransforms()[ToBone] * F.Partner.World;
				Distance = FMath::Max(Distance, FVector::Distance(From.GetLocation(), To.GetLocation()));
				Angle = FMath::Max(Angle, FMath::RadiansToDegrees(From.GetRotation().AngularDistance((To.GetRotation() * Grip).GetNormalized())));
			}
			AddInfo(FString::Printf(TEXT("%s reloaded sequences, 21 samples, peak %.4f cm / %.4f degrees"), State, Distance, Angle));
			TestTrue(TEXT("Saved pose contact tolerance"), Distance <= 5. && Angle <= 5.);
		}
		return !HasAnyErrors();
	}
}
#endif
