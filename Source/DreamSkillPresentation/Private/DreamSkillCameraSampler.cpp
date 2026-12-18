// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCameraSampler.h"
#include "Algo/BinarySearch.h"

namespace UE::DreamSkill::Camera
{
	using EEase = EDreamSkillCameraEase;

	static int32 Segment(const FDreamSkillCameraRig& Rig, int32 TimeMs)
	{
		return Algo::UpperBoundBy(Rig.Keys, TimeMs, &FDreamSkillCameraKey::TimeMs) - 1;
	}

	// Integrate the same frequency curve used by the lens inspector. Changing frequency at
	// a key must not jump the phase. A backward scrub never inherits a previous frame.
	static double Cycles(const FDreamSkillCameraRig& Rig, int32 TimeMs)
	{
		double Result = 0.;
		for (int32 I = 0; I + 1 < Rig.Keys.Num(); ++I)
		{
			const auto& A = Rig.Keys[I];
			const auto& B = Rig.Keys[I + 1];
			if (TimeMs <= A.TimeMs) { break; }
			const double Span = double(B.TimeMs) - A.TimeMs;
			if (Span <= 0.) { break; }
			const double T = FMath::Min(1., (TimeMs - double(A.TimeMs)) / Span);
			double Area = T * T * .5;
			if (A.Ease == EEase::Step) { Area = 0.; }
			else if (A.Ease != EEase::Linear) { Area = T * T * T * (1. - T * .5); }
			Result += .001 * Span * (A.FrequencyHz * T + (B.FrequencyHz - A.FrequencyHz) * Area);
		}
		return Result;
	}

	// Non-uniform cubic Hermite tangents are expressed in cm per segment, not cm per key.
	static FVector Rail(const TArray<FDreamSkillCameraKey>& Keys, int32 Index, double Alpha)
	{
		const auto& A = Keys[Index];
		const auto& B = Keys[Index + 1];
		const auto& Prev = Keys[FMath::Max(0, Index - 1)];
		const auto& Next = Keys[FMath::Min(Keys.Num() - 1, Index + 2)];
		const double Span = double(B.TimeMs) - A.TimeMs;
		const FVector First = (B.Position - Prev.Position) * (Span / FMath::Max(1., double(B.TimeMs) - Prev.TimeMs));
		const FVector Last = (Next.Position - A.Position) * (Span / FMath::Max(1., double(Next.TimeMs) - A.TimeMs));
		return FMath::CubicInterp(A.Position, First, B.Position, Last, Alpha);
	}
}

bool FDreamSkillCameraSampler::Interpolate(const FDreamSkillCameraRig& Rig, int32 TimeMs, FDreamSkillCameraKey& Out)
{
	using namespace UE::DreamSkill::Camera;
	if (!Rig.bEnabled || Rig.Keys.Num() < 2 || TimeMs < 0) { return false; }
	const int32 I = Segment(Rig, TimeMs);
	if (!Rig.Keys.IsValidIndex(I)) { return false; }
	const auto& A = Rig.Keys[I];
	if (I == Rig.Keys.Num() - 1 || A.TimeMs == TimeMs || A.Ease == EEase::Step)
	{
		Out = A;
		Out.TimeMs = TimeMs;
		return true;
	}
	const auto& B = Rig.Keys[I + 1];
	if (B.TimeMs <= A.TimeMs) { return false; }
	const double T = (double(TimeMs) - A.TimeMs) / (double(B.TimeMs) - A.TimeMs);
	const double Alpha = A.Ease == EEase::Linear ? T : T * T * (3.0 - 2.0 * T);
	auto Mix = [Alpha](double From, double To) { return From + (To - From) * Alpha; };
	Out = A;
	Out.TimeMs = TimeMs;
	Out.Position = A.Ease == EEase::Rail ? Rail(Rig.Keys, I, T) : FMath::Lerp(A.Position, B.Position, Alpha);
	// Preserve authored revolutions, including long-way rolls and unwrapped Sequencer angles.
	Out.Rotation = FRotator(Mix(A.Rotation.Pitch, B.Rotation.Pitch), Mix(A.Rotation.Yaw, B.Rotation.Yaw),
		Mix(A.Rotation.Roll, B.Rotation.Roll));
	Out.FOV = float(Mix(A.FOV, B.FOV));
	Out.FocusCm = float(Mix(A.FocusCm, B.FocusCm));
	Out.Aperture = float(Mix(A.Aperture, B.Aperture));
	Out.OrbitDeg = float(Mix(A.OrbitDeg, B.OrbitDeg));
	Out.ShakeCm = float(Mix(A.ShakeCm, B.ShakeCm));
	Out.FrequencyHz = float(Mix(A.FrequencyHz, B.FrequencyHz));
	return true;
}

bool FDreamSkillCameraSampler::Sample(const FDreamSkillCameraRig& Rig, int32 TimeMs, const FTransform& Anchor,
	const FTransform* Target, FMinimalViewInfo& Out)
{
	FDreamSkillCameraKey K;
	if (!Anchor.IsValid() || (!Rig.LookAt.IsNone() && (!Target || !Target->IsValid())) ||
		!Interpolate(Rig, TimeMs, K)) { return false; }
	const FVector Local = Rig.Pivot + (K.Position - Rig.Pivot).RotateAngleAxis(K.OrbitDeg, FVector::UpVector);
	FVector Location = Anchor.TransformPositionNoScale(Local);
	FQuat Rotation = Anchor.GetRotation() * K.Rotation.Quaternion();
	if (!Rig.LookAt.IsNone())
	{
		const FVector Axis = Target->TransformPositionNoScale(Rig.Pivot) - Location;
		if (Axis.IsNearlyZero()) { return false; }
		Rotation = Axis.Rotation().Quaternion() * K.Rotation.Quaternion();
	}
	if (K.ShakeCm > 0.f)
	{
		const double Phase = 2. * UE_DOUBLE_PI * UE::DreamSkill::Camera::Cycles(Rig, TimeMs);
		const FVector Jitter(0., .8 * FMath::Sin(Phase), .6 * FMath::Sin(Phase * 1.71));
		Location += Rotation.RotateVector(Jitter) * K.ShakeCm;
	}
	if (Location.ContainsNaN() || Rotation.ContainsNaN() || !FMath::IsFinite(K.FOV) || K.FOV <= 0.f || K.FOV >= 180.f ||
		!FMath::IsFinite(K.FocusCm) || K.FocusCm <= 0.f || !FMath::IsFinite(K.Aperture) || K.Aperture <= 0.f) { return false; }
	Out.Location = Location;
	Out.Rotation = Rotation.Rotator();
	Out.FOV = K.FOV;
	Out.ProjectionMode = ECameraProjectionMode::Perspective;
	if (Out.PostProcessBlendWeight <= 0.f)
	{
		Out.PostProcessSettings = FPostProcessSettings();
		Out.PostProcessBlendWeight = 1.f;
	}
	auto& Lens = Out.PostProcessSettings;
	Lens.bOverride_DepthOfFieldFocalDistance = true;
	Lens.DepthOfFieldFocalDistance = K.FocusCm;
	Lens.bOverride_DepthOfFieldFstop = true;
	Lens.DepthOfFieldFstop = K.Aperture;
	Lens.bOverride_DepthOfFieldMinFstop = true;
	Lens.DepthOfFieldMinFstop = FMath::Min(K.Aperture, 1.0f);
	return true;
}
