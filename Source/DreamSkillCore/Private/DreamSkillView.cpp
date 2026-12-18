// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillView.h"

bool FDreamSkillViewSpec::Validate(int32 DurationMs, FString& Error, FName* OutField) const
{
	Error.Reset();
	if (OutField) { *OutField = NAME_None; }
	if (!bEnabled) { return true; }
	auto Reject = [&](FName Field, const TCHAR* Reason)
	{
		if (OutField) { *OutField = Field; }
		Error = TEXT("View.") + Field.ToString() + TEXT(": ") + Reason;
		return false;
	};
	if (Mode != EDreamSkillViewMode::World && Mode != EDreamSkillViewMode::Override)
	{
		return Reject(TEXT("Mode"), TEXT("Expected World or Override."));
	}
	if (DurationMs <= 0) { return Reject(TEXT("Duration"), TEXT("Expected a timed action.")); }
	if (EnterMs < 0 || EnterMs >= DurationMs) { return Reject(TEXT("Enter"), TEXT("Expected a time inside the action.")); }
	if (ReturnMs <= EnterMs || ReturnMs >= DurationMs) { return Reject(TEXT("Return"), TEXT("Expected Enter < Return < Duration.")); }
	if (RecoverMs <= ReturnMs || RecoverMs > DurationMs) { return Reject(TEXT("Recover"), TEXT("Expected Return < Recover <= Duration.")); }
	if (FadeMs < 0 || FadeMs > (ReturnMs - EnterMs) / 2)
	{
		return Reject(TEXT("Fade"), TEXT("The two fades must fit between Enter and Return."));
	}
	if (!FMath::IsFinite(Exposure) || FMath::Abs(Exposure) > 8.f)
	{
		return Reject(TEXT("Exposure"), TEXT("Expected a finite adjustment in [-8, 8] EV."));
	}
	return true;
}
