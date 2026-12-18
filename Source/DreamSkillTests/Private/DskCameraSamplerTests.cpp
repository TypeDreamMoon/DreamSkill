// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCameraSampler.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace UE::DreamSkill::Tests::CameraSampler
{
	using EEase = EDreamSkillCameraEase;
	using FSampler = FDreamSkillCameraSampler;

	static FDreamSkillCameraRig MakeTrack()
	{
		FDreamSkillCameraRig Track;
		Track.bEnabled = true;
		Track.Anchor = TEXT("Self");
		Track.Keys.SetNum(4);
		const int32 Times[] = {0, 400, 1000, 1800};
		for (int32 I = 0; I < 4; ++I)
		{
			auto& Key = Track.Keys[I];
			Key.Id = FName(*FString::Printf(TEXT("P%d"), I));
			Key.TimeMs = Times[I];
			Key.Position = FVector(I * 100., I == 2 ? 20. : 100., 50.);
			Key.FOV = 40.f + 10.f * I;
			Key.Rotation.Yaw = I * 270.;
		}
		return Track;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSegments, "DreamSkill.Presentation.CameraRig.Sampler.Segments",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSegments::RunTest(const FString&)
	{
		auto Track = MakeTrack();
		FDreamSkillCameraKey K;
		TestTrue(TEXT("Pre-roll is not an implicit frame"), !FSampler::Interpolate(Track, -1, K));
		TestTrue(TEXT("Unwrapped, authored yaw"), FSampler::Interpolate(Track, 200, K) &&
			K.Rotation.Yaw == 135. && K.Position.Equals(FVector(50, 100, 50)) && K.FOV == 45.f);
		Track.Keys[0].Ease = EEase::Step;
		TestTrue(TEXT("Step is left-continuing until the exact new key"), FSampler::Interpolate(Track, 399, K) &&
			K.Rotation.Yaw == 0 && FSampler::Interpolate(Track, 400, K) && K.Rotation.Yaw == 270.);
		Track.Keys[0].Ease = EEase::Smooth;
		TestTrue(TEXT("Smoothstep at one quarter"), FSampler::Interpolate(Track, 100, K) &&
			FMath::IsNearlyEqual(K.Position.X, 15.625) && FMath::IsNearlyEqual(K.FOV, 41.5625f));
		Track.Keys[1].Ease = EEase::Rail;
		const FVector Expected = .5 * (Track.Keys[1].Position + Track.Keys[2].Position)
			+ .125 * ((Track.Keys[2].Position - Track.Keys[0].Position) * .6
				- (Track.Keys[3].Position - Track.Keys[1].Position) * (600. / 1400.));
		TestTrue(TEXT("Nonuniform rail midpoint"), FSampler::Interpolate(Track, 700, K) &&
			K.Position.Equals(Expected, 1.e-5) && FMath::IsNearlyEqual(K.FOV, 55.f));
		TestTrue(TEXT("Hold last lens past the last key"), FSampler::Interpolate(Track, 1900, K) && K.FOV == 70.f);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTracking, "DreamSkill.Presentation.CameraRig.Sampler.Tracking",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTracking::RunTest(const FString&)
	{
		auto Track = MakeTrack();
		Track.LookAt = TEXT("Other");
		Track.Pivot = FVector(0, 0, 50);
		Track.Keys[0].OrbitDeg = 90;
		Track.Keys[0].Rotation.Roll = 15.;
		const FTransform Anchor(FRotator(0,90,0), FVector(200,300,100), FVector(2));
		const FTransform Target(FVector(400,300,200));
		FMinimalViewInfo Camera;
		Camera.PostProcessBlendWeight = 0;
		TestTrue(TEXT("Scale-independent anchor frame, independent target and bank"),
			FSampler::Sample(Track, 0, Anchor, &Target, Camera) && Camera.Location.Equals(FVector(200, 200, 150), .001) &&
			Camera.Rotation.Vector().Equals(FVector(200,100,100).GetSafeNormal(), .001) &&
			FMath::IsNearlyEqual(Camera.Rotation.Roll, 15., .001));
		TestTrue(TEXT("Focus and aperture restore camera post process when base weight was zero"),
			Camera.PostProcessBlendWeight == 1.f && Camera.PostProcessSettings.bOverride_DepthOfFieldFocalDistance &&
			Camera.PostProcessSettings.bOverride_DepthOfFieldFstop && Camera.PostProcessSettings.DepthOfFieldFocalDistance == 500.f &&
			Camera.PostProcessSettings.DepthOfFieldFstop == 4.f);
		const auto Saved = Camera.Location;
		const FTransform Coincident(Saved - Track.Pivot);
		TestTrue(TEXT("Invalid targets cannot modify the output"), !FSampler::Sample(Track, 0, Anchor, nullptr, Camera) &&
			!FSampler::Sample(Track, 0, Anchor, &Coincident, Camera) && Camera.Location == Saved);
		for (auto& Key : Track.Keys) { Key.ShakeCm = 3.f; Key.FrequencyHz = 3.f + .003f * Key.TimeMs; }
		Track.Keys[0].Ease = EEase::Rail;
		const auto Sample = [&](int32 At, FMinimalViewInfo& Out) { return FSampler::Sample(Track, At, Anchor, &Target, Out); };
		FMinimalViewInfo First;
		if (!Sample(378, First)) { return false; }
		for (const int32 At : {1799, 1140, 392, 1, 378, 378}) { TestTrue(TEXT("Non-monotone scrubbing"), Sample(At, Camera)); }
		TestTrue(TEXT("Jitter independent of sample history"), Camera.Location.Equals(First.Location, 1.e-8) &&
			Camera.Rotation.Equals(First.Rotation, 1.e-8));
		return !HasAnyErrors();
	}
}
#endif
