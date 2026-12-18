// Copyright DreamMoon. All Rights Reserved.

#include "DskCameraSequence.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskWorkspace.h"
#include "DreamSkillCameraSampler.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "LevelSequence.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "MovieScene.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Sections/MovieSceneFloatSection.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

namespace UE::DreamSkill::Editor::CameraSequenceTests
{
	bool VerifyPlayback(FAutomationTestBase& Test, ULevelSequence* Sequence, const FDreamSkillCameraRig& Rig, const FTransform& Anchor);

	struct FExample
	{
		FWorkspace Doc;
		FDreamSkillAction Dolly, Orbit;
		FString Fingerprint;
		const FTransform Anchor = FTransform(FRotator(0, 30, 0), FVector(310, 80, 12));

		bool Open(FAutomationTestBase& Test)
		{
			const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
			FString Error;
			if (!Test.TestTrue(TEXT("Compile both camera examples"), Plugin && Doc.Open(Plugin->GetBaseDir() /
				TEXT("Examples/CameraRig/CameraRig.dsks"), Error) && Doc.Valid()
				&& Doc.FindAction(TEXT("Dolly.Cast")) && Doc.FindAction(TEXT("Orbit.Cast")))) { return false; }
			Dolly = *Doc.FindAction(TEXT("Dolly.Cast"));
			Orbit = *Doc.FindAction(TEXT("Orbit.Cast"));
			Fingerprint = Doc.Set().Fingerprint;
			return true;
		}
	};

	struct FEditable
	{
		UMovieScene3DTransformSection* Transform = nullptr;
		UMovieSceneCameraCutSection* Cut = nullptr;
		UMovieSceneFloatSection* FOV = nullptr;
		UMovieSceneFloatSection* Focus = nullptr;
		UMovieSceneFloatSection* Aperture = nullptr;

		bool Find(ULevelSequence* Sequence)
		{
			const auto* Scene = Sequence ? Sequence->GetMovieScene() : nullptr;
			if (!Scene || !Scene->GetCameraCutTrack() || Scene->GetCameraCutTrack()->GetAllSections().Num() != 1) { return false; }
			Cut = Cast<UMovieSceneCameraCutSection>(Scene->GetCameraCutTrack()->GetAllSections()[0]);
			for (const auto& Binding : Scene->GetBindings())
			{
				for (auto* Track : Binding.GetTracks())
				{
					if (Track->GetAllSections().Num() != 1) { return false; }
					auto* Part = Track->GetAllSections()[0];
					if (auto* Motion = Cast<UMovieScene3DTransformSection>(Part)) { Transform = Motion; }
					if (auto* Lens = Cast<UMovieSceneFloatTrack>(Track))
					{
						auto* Value = Cast<UMovieSceneFloatSection>(Part);
						if (Lens->GetPropertyPath() == TEXT("FieldOfView")) { FOV = Value; }
						if (Lens->GetPropertyPath() == TEXT("FocusSettings.ManualFocusDistance")) { Focus = Value; }
						if (Lens->GetPropertyPath() == TEXT("CurrentAperture")) { Aperture = Value; }
					}
				}
			}
			return Cut && Transform && FOV && Focus && Aperture && Transform->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>().Num() >= 6;
		}
	};

	static bool CheckDolly(FAutomationTestBase& Test, FExample& Example, ULevelSequence* Sequence)
	{
		FEditable Tracks;
		if (!Test.TestTrue(TEXT("Find live camera cut and transform, FOV, focus and aperture sections"), Tracks.Find(Sequence))) { return false; }
		FDreamSkillCameraRig Back;
		FString Report;
		if (!ImportCameraSequence(Sequence, Example.Dolly, Example.Fingerprint, Back, Report)) { Test.AddError(Report); return false; }
		const auto& Original = Example.Dolly.CameraRig;
		if (!Test.TestTrue(TEXT("Source IDs and values survive unchanged"), Back.Keys.Num() >= 2 &&
			FDreamSkillCameraRig::StaticStruct()->CompareScriptStruct(&Original, &Back, 0))) { return false; }

		// Simulate edits in the actual sections. No cached source value should win over these.
		const auto Axes = Tracks.Transform->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
		ON_SCOPE_EXIT
		{
			const auto& Key = Original.Keys[1];
			Axes[0]->GetData().GetValues()[1].Value = Key.Position.X;
			Axes[5]->GetData().GetValues()[1].Value = Key.Rotation.Yaw;
			Tracks.FOV->GetChannel().GetData().GetValues()[1].Value = Key.FOV;
			Tracks.Focus->GetChannel().GetData().GetValues()[1].Value = Key.FocusCm;
			Tracks.Aperture->GetChannel().GetData().GetValues()[1].Value = Key.Aperture;
		};
		Axes[0]->GetData().GetValues()[1].Value += 37.25;
		Axes[5]->GetData().GetValues()[1].Value += 390.;
		Tracks.FOV->GetChannel().GetData().GetValues()[1].Value = 61.f;
		Tracks.Focus->GetChannel().GetData().GetValues()[1].Value = 337.f;
		Tracks.Aperture->GetChannel().GetData().GetValues()[1].Value = 5.f;
		if (!ImportCameraSequence(Sequence, Example.Dolly, Example.Fingerprint, Back, Report)) { Test.AddError(Report); return false; }
		const auto& Edited = Back.Keys[1];
		return Test.TestTrue(TEXT("Track edits and long Euler turns return under the original key ID"),
			Edited.Id == Original.Keys[1].Id && Edited.Position.X == Original.Keys[1].Position.X + 37.25 &&
			Edited.Rotation.Yaw == Original.Keys[1].Rotation.Yaw + 390. && Edited.FOV == 61.f && Edited.FocusCm == 337.f && Edited.Aperture == 5.f);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoundTrip, "DreamSkill.Editor.CameraSequence.RoundTrip",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRoundTrip::RunTest(const FString&)
	{
		FExample Example;
		if (!Example.Open(*this)) { return false; }
		FString Report;
		ULevelSequence* Sequence = nullptr;
		Example.Dolly.CameraRig.Keys[0].Ease = EDreamSkillCameraEase::Step;
		if (!ExportCameraSequence(Example.Dolly, Example.Fingerprint, {}, false, Example.Anchor, nullptr, Sequence, Report))
		{
			AddError(Report);
			return false;
		}
		if (!CheckDolly(*this, Example, Sequence)) { return false; }
		FEditable Tracks;
		if (!Tracks.Find(Sequence)) { return false; }
		const auto& Keys = Example.Dolly.CameraRig.Keys;
		float Held = 0;
		TestTrue(TEXT("A Step owns the interval up to the next key"), Tracks.FOV->GetChannel().Evaluate(
			FFrameTime(FFrameNumber(Keys[1].TimeMs - 1)), Held) && Held == Keys[0].FOV);
		FDreamSkillCameraRig Back = Example.Orbit.CameraRig;
		auto Reject = [&](const FDreamSkillAction& Current, const FString& Fingerprint)
		{
			return !ImportCameraSequence(Sequence, Current, Fingerprint, Back, Report) && !Report.IsEmpty()
				&& Back.LookAt == Example.Orbit.CameraRig.LookAt;
		};
		auto Changed = Example.Dolly;
		Changed.CameraRig.Keys[0].FocusCm += 1.f;
		TestTrue(TEXT("Reject stale source and changed rig"), Reject(Example.Dolly, Example.Fingerprint + TEXT("changed"))
			&& Reject(Changed, Example.Fingerprint) && Reject(Example.Orbit, Example.Fingerprint));
		auto& Channel = Tracks.FOV->GetChannel();
		Channel.GetData().GetValues()[1].InterpMode = RCIM_Cubic;
		TestTrue(TEXT("Unsupported tangent cannot silently become linear"), Reject(Example.Dolly, Example.Fingerprint));
		Channel.GetData().GetValues()[1].InterpMode = RCIM_Linear;
		Channel.AddLinearKey(FFrameNumber(300), 60.f);
		TestTrue(TEXT("Reject unsynchronized extra key"), Reject(Example.Dolly, Example.Fingerprint));
		return !HasAnyErrors();
	}

	static bool CheckOrbit(FAutomationTestBase& Test, FExample& Example, ULevelSequence* Sequence)
	{
		FEditable Tracks;
		if (!Test.TestTrue(TEXT("Baked camera has editable sections"), Tracks.Find(Sequence))) { return false; }
		FDreamSkillCameraRig Back;
		FString Report;
		Test.TestTrue(TEXT("A bake cannot overwrite authored rails and tracking"),
			!ImportCameraSequence(Sequence, Example.Orbit, Example.Fingerprint, Back, Report) && Report.Contains(TEXT("LookAt")));
		const auto Axes = Tracks.Transform->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
		for (const int32 Ms : {0, 173, 972, 1275, 2186, 3317, 3400})
		{
			FMinimalViewInfo Expected;
			double Values[6] = {};
			float FOV = 0, Focus = 0, Aperture = 0;
			const FFrameTime Time{FFrameNumber(Ms)};
			for (int32 I = 0; I < 6; ++I) { if (!Axes[I]->Evaluate(Time, Values[I])) { Test.AddError(TEXT("Missing transform sample")); return false; } }
			Test.TestTrue(FString::Printf(TEXT("Baked world camera agrees at %d ms"), Ms),
				FDreamSkillCameraSampler::Sample(Example.Orbit.CameraRig, Ms, Example.Anchor, &Example.Anchor, Expected)
				&& FVector(Values[0], Values[1], Values[2]).Equals(Expected.Location, .001)
				&& FRotator(Values[4], Values[5], Values[3]).Equals(Expected.Rotation, .001)
				&& Tracks.FOV->GetChannel().Evaluate(Time, FOV) && FMath::IsNearlyEqual(FOV, Expected.FOV, .001f)
				&& Tracks.Focus->GetChannel().Evaluate(Time, Focus) && FMath::IsNearlyEqual(Focus, Expected.PostProcessSettings.DepthOfFieldFocalDistance, .001f)
				&& Tracks.Aperture->GetChannel().Evaluate(Time, Aperture) && FMath::IsNearlyEqual(Aperture, Expected.PostProcessSettings.DepthOfFieldFstop, .001f));
		}
		return !Test.HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBake, "DreamSkill.Editor.CameraSequence.BakedOrbit",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBake::RunTest(const FString&)
	{
		FExample Example;
		if (!Example.Open(*this)) { return false; }
		ULevelSequence* Sequence = nullptr;
		FString Report;
		TestTrue(TEXT("Each non-reversible feature is named"),
			!ExportCameraSequence(Example.Orbit, Example.Fingerprint, {}, false, Example.Anchor, &Example.Anchor, Sequence, Report)
			&& !Sequence && Report.Contains(TEXT("LookAt")) && Report.Contains(TEXT("Orbit")) && Report.Contains(TEXT("Rail"))
			&& Report.Contains(TEXT("Smooth")) && Report.Contains(TEXT("Shake")));
		if (!ExportCameraSequence(Example.Orbit, Example.Fingerprint, {}, true, Example.Anchor, &Example.Anchor, Sequence, Report))
		{
			AddError(Report);
			return false;
		}
		return CheckOrbit(*this, Example, Sequence);
	}

	static bool ReviewFiles(FAutomationTestBase& Test, FString& Folder, TArray<FString>& Files)
	{
		Folder.RemoveFromEnd(TEXT("/"));
		FString Disk;
		if (!Folder.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) || !FPackageName::IsValidLongPackageName(Folder)
			|| !FPackageName::TryConvertLongPackageNameToFilename(Folder, Disk)
			|| !FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Disk), FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir())))
		{
			Test.AddError(TEXT("Choose an isolated project /Game/ review folder."));
			return false;
		}
		IFileManager::Get().FindFiles(Files, *(Disk / TEXT("*.uasset")), true, false);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSave, "DreamSkillCamera.Sequence.Save",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSave::RunTest(const FString&)
	{
		FString Folder;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-DreamSkillCameraSave="), Folder)) { return true; }
		TArray<FString> Files;
		if (!ReviewFiles(*this, Folder, Files) || !TestTrue(TEXT("Use a fresh output folder"), Files.IsEmpty())) { return false; }
		FExample Example;
		if (!Example.Open(*this)) { return false; }
		for (bool bBake : {false, true})
		{
			FString Report;
			ULevelSequence* Sequence = nullptr;
			if (!ExportCameraSequence(bBake ? Example.Orbit : Example.Dolly, Example.Fingerprint,
				Folder, bBake, Example.Anchor, &Example.Anchor, Sequence, Report)) { AddError(Report); return false; }
			AddInfo(Report);
			TestTrue(TEXT("Persistent Level Sequence"), Sequence && Sequence->IsAsset() && !Sequence->GetPackage()->IsDirty());
		}
		return ReviewFiles(*this, Folder, Files) && TestTrue(TEXT("Two new assets"), Files.Num() == 2);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRead, "DreamSkillCamera.Sequence.Read",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRead::RunTest(const FString&)
	{
		FString Folder;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-DreamSkillCameraRead="), Folder)) { return true; }
		TArray<FString> Files;
		if (!ReviewFiles(*this, Folder, Files) || !TestTrue(TEXT("Check exactly two saved sequences"), Files.Num() == 2)) { return false; }
		FExample Example;
		if (!Example.Open(*this)) { return false; }
		bool bLocal = false, bBaked = false;
		for (const auto& File : Files)
		{
			const FString Name = FPaths::GetBaseFilename(File);
			if (!TestTrue(TEXT("Recognized review sequence"), Name.StartsWith(TEXT("LS_DreamSkill_")))) { return false; }
			const FString ObjectPath = Folder / Name + TEXT(".") + Name;
			auto* Asset = LoadObject<ULevelSequence>(nullptr, *ObjectPath);
			if (!TestNotNull(*ObjectPath, Asset)) { return false; }
			auto& Meta = Asset->GetPackage()->GetMetaData();
			if (!TestTrue(TEXT("Source fingerprint survives reload"), Meta.GetValue(Asset, TEXT("DreamSkill.SourceFingerprint")) == Example.Fingerprint))
			{
				return false;
			}
			const FString Space = Meta.GetValue(Asset, TEXT("DreamSkill.Space"));
			AddInfo(ObjectPath + TEXT("    ") + Space);
			if (Space == TEXT("Local"))
			{
				bLocal = CheckDolly(*this, Example, Asset) && VerifyPlayback(*this, Asset, Example.Dolly.CameraRig, FTransform::Identity);
			}
			else if (Space == TEXT("Baked"))
			{
				bBaked = CheckOrbit(*this, Example, Asset) && VerifyPlayback(*this, Asset, Example.Orbit.CameraRig, Example.Anchor);
			}
			else { AddError(TEXT("Missing camera space metadata.")); }
		}
		return TestTrue(TEXT("Reimported a real channel edit and sampled the separate orbit bake"), bLocal && bBaked);
	}
}
#endif
