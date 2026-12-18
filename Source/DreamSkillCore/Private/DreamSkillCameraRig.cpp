// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCameraRig.h"

namespace UE::DreamSkill::RigValidation
{
	static bool InRange(double Value, double Min, double Max)
	{
		return FMath::IsFinite(Value) && Value >= Min && Value <= Max;
	}

	static bool Point(const FVector& Value)
	{
		return InRange(Value.X, -1.e6, 1.e6) && InRange(Value.Y, -1.e6, 1.e6) && InRange(Value.Z, -1.e6, 1.e6);
	}
}

bool FDreamSkillCameraKey::Validate(int32 DurationMs, FString& Error, FName* OutField) const
{
	using namespace UE::DreamSkill::RigValidation;
	Error.Reset();
	if (OutField) { *OutField = NAME_None; }
	auto Reject = [&](FName Field, const TCHAR* Reason)
	{
		if (OutField) { *OutField = Field; }
		Error = TEXT("CameraRig.Keys.") + Id.ToString() + TEXT(".") + Field.ToString() + TEXT(": ") + Reason;
		return false;
	};
	if (Id.IsNone()) { return Reject(TEXT("Id"), TEXT("Expected a name.")); }
	if (TimeMs < 0 || TimeMs > DurationMs) { return Reject(TEXT("Time"), TEXT("Expected a time between zero and View.Recover.")); }
	if (!Point(Position)) { return Reject(TEXT("Position"), TEXT("Expected finite coordinates within +/-1000000 cm.")); }
	if (!InRange(Rotation.Pitch, -3600., 3600.) || !InRange(Rotation.Yaw, -3600., 3600.) || !InRange(Rotation.Roll, -3600., 3600.))
	{
		return Reject(TEXT("Rotation"), TEXT("Expected finite angles within +/-3600 degrees."));
	}
	if (!InRange(FOV, 5., 170.)) { return Reject(TEXT("FOV"), TEXT("Expected [5, 170] degrees.")); }
	if (!InRange(FocusCm, 1., 1.e6)) { return Reject(TEXT("Focus"), TEXT("Expected [1, 1000000] cm.")); }
	if (!InRange(Aperture, 1., 32.)) { return Reject(TEXT("Aperture"), TEXT("Expected an f-stop in [1, 32].")); }
	if (!InRange(OrbitDeg, -3600., 3600.)) { return Reject(TEXT("Orbit"), TEXT("Expected an angle within +/-3600 degrees.")); }
	if (!InRange(ShakeCm, 0., 100.)) { return Reject(TEXT("Shake"), TEXT("Expected [0, 100] cm.")); }
	if (!InRange(FrequencyHz, 0., 120.) || (ShakeCm > 0.f && FrequencyHz == 0.f))
	{
		return Reject(TEXT("Frequency"), TEXT("Expected [0, 120] Hz and positive with nonzero shake."));
	}
	if (Ease > EDreamSkillCameraEase::Rail) { return Reject(TEXT("Ease"), TEXT("Expected Linear, Smooth, Step or Rail.")); }
	return true;
}

bool FDreamSkillCameraRig::Validate(int32 DurationMs, FString& Error) const
{
	Error.Reset();
	if (!bEnabled) { return true; }
	if (Anchor.IsNone()) { Error = TEXT("CameraRig.Anchor requires a role."); return false; }
	if (!UE::DreamSkill::RigValidation::Point(Pivot)) { Error = TEXT("CameraRig.Pivot requires finite coordinates within +/-1000000 cm."); return false; }
	if (Keys.Num() < 2) { Error = TEXT("CameraRig requires at least two keys."); return false; }
	TSet<FName> Ids;
	int32 Previous = INDEX_NONE;
	for (const auto& Key : Keys)
	{
		if (!Key.Validate(DurationMs, Error)) { return false; }
		if (Ids.Contains(Key.Id)) { Error = TEXT("Duplicate CameraRig key: ") + Key.Id.ToString(); return false; }
		if (Key.TimeMs <= Previous || (Previous == INDEX_NONE && Key.TimeMs != 0))
		{
			Error = TEXT("CameraRig key times must start at zero and strictly increase: ") + Key.Id.ToString();
			return false;
		}
		if (LookAt == Anchor && Key.Position.Equals(Pivot, UE_KINDA_SMALL_NUMBER))
		{
			Error = TEXT("CameraRig cannot look at its own position: ") + Key.Id.ToString();
			return false;
		}
		Ids.Add(Key.Id);
		Previous = Key.TimeMs;
	}
	return true;
}
