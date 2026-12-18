// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSpace.h"
#include "DreamSkillDefinition.h"

namespace UE::DreamSkill::Space
{
	// Published assets and programmatic requests must obey the same symbolic binding
	// boundary as the DSL. In particular a package or object path is never a scene ID.
	static bool BindingName(FName Name)
	{
		if (Name.IsNone()) { return false; }
		const FString Text = Name.ToString();
		for (int32 I = 0; I < Text.Len(); ++I)
		{
			const TCHAR Ch = Text[I];
			if (Ch != TEXT('_') && !FChar::IsAlpha(Ch) && !(Ch >= 0x3400 && Ch <= 0x9fff) && !(I && FChar::IsDigit(Ch))) { return false; }
		}
		return !Text.IsEmpty();
	}
}

bool FDreamSkillSpaceSpec::Validate(const FDreamSkillAction& Action, FString& Error, FName* OutField) const
{
	Error.Reset();
	if (OutField) { *OutField = NAME_None; }
	if (!bEnabled) { return true; }
	auto Reject = [&](FName Field, const TCHAR* Reason)
	{
		if (OutField) { *OutField = Field; }
		Error = TEXT("Space.") + Field.ToString() + TEXT(": ") + Reason;
		return false;
	};
	if (Mode != EDreamSkillSpaceMode::Isolated && Mode != EDreamSkillSpaceMode::Hybrid)
	{
		return Reject(TEXT("Mode"), TEXT("Expected Isolated or Hybrid."));
	}
	if (Fallback != EDreamSkillSpaceFallback::World && Fallback != EDreamSkillSpaceFallback::Short)
	{
		return Reject(TEXT("Fallback"), TEXT("Expected World or Short."));
	}
	if (!UE::DreamSkill::Space::BindingName(Scene)) { return Reject(TEXT("Scene"), TEXT("Expected a scene binding key, not a map path.")); }
	if (!UE::DreamSkill::Space::BindingName(Role)) { return Reject(TEXT("Role"), TEXT("Expected an actor role name.")); }
	if (!Action.View.bEnabled || Action.bInstant || Action.Pair.bEnabled) { return Reject(TEXT("View"), TEXT("A timed viewer action is required.")); }
	if (!Action.View.Validate(Action.DurationMs, Error, OutField)) { return false; }
	if (EnterMs != Action.View.EnterMs) { return Reject(TEXT("Enter"), TEXT("Must resolve to View.Enter.")); }
	if (ReturnMs != Action.View.ReturnMs) { return Reject(TEXT("Return"), TEXT("Must resolve to View.Return.")); }

	// One full BGRA8 surface fits in 64 MiB. Device and concurrent-view budgets can
	// still be tighter and must be checked when the optional adapter creates the view.
	if (Size.X < 1 || Size.X > 4096) { return Reject(TEXT("Width"), TEXT("Expected 1..4096 pixels.")); }
	if (Size.Y < 1 || Size.Y > 4096) { return Reject(TEXT("Height"), TEXT("Expected 1..4096 pixels.")); }
	if (BudgetSize.X < 1 || BudgetSize.X > Size.X) { return Reject(TEXT("BudgetWidth"), TEXT("Expected 1..Width pixels.")); }
	if (BudgetSize.Y < 1 || BudgetSize.Y > Size.Y) { return Reject(TEXT("BudgetHeight"), TEXT("Expected 1..Height pixels.")); }
	if (Action.CameraRig.bEnabled)
	{
		return Action.CameraRig.Validate(Action.View.RecoverMs, Error);
	}
	if (Action.Stage.IsEmpty() && !Action.Clips.ContainsByPredicate([](const FDreamSkillClip& Clip)
	{
		return Clip.bPresentation && Clip.Track == TEXT("camera") &&
			(Clip.Verb == TEXT("cut") || Clip.Verb == TEXT("blend") || Clip.Verb == TEXT("whip"));
	}))
	{
		return Reject(TEXT("Camera"), TEXT("Expected a CameraRig or an authored stage camera."));
	}
	return true;
}
