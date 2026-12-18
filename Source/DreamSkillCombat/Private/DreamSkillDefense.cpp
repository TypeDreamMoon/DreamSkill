// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillDefense.h"

void FDreamSkillDefense::ReadWindows(const FDreamSkillAction& Action)
{
	for (const FDreamSkillClip& Clip : Action.Clips)
	{
		if (Clip.Track != TEXT("defense") || Clip.bPresentation || Clip.StartMs < 0
			|| Clip.EndMs <= Clip.StartMs || Clip.EndMs > Action.DurationMs) { continue; }

		// The compiler preserves whitespace around the dots of a qualified damage type.
		TArray<FString> Words;
		Clip.Arguments.Replace(TEXT("."), TEXT(" . ")).ParseIntoArrayWS(Words);
		FName Grant;
		if (Clip.Verb == TEXT("perfect"))
		{
			if (Words.Num() < 3 || !Words.Last(1).Equals(TEXT("grant"), ESearchCase::CaseSensitive)
				|| Words.Last().Len() >= NAME_SIZE || Words.Last() == TEXT(".")) { continue; }
			Grant = FName(*Words.Last());
			if (Grant.IsNone()) { continue; }
			Words.SetNum(Words.Num() - 2, EAllowShrinking::No);
		}
		else if (Clip.Verb != TEXT("immune")) { continue; }

		bool bValid = Words.Num() % 2 == 1;
		for (int32 Index = 0; bValid && Index < Words.Num(); ++Index)
		{
			bValid = (Words[Index] == TEXT(".")) == (Index % 2 == 1);
		}
		if (!bValid) { continue; }
		const FString Type = FString::Join(Words, TEXT(""));
		if (Type.Len() >= NAME_SIZE) { continue; }
		Windows.Add(FWindow{Clip.StartMs, Clip.EndMs, FName(*Type), Grant});
	}
}

EDreamSkillDefense FDreamSkillDefense::Resolve(const FDreamSkillAction& Action, const FDreamSkillActionHandle& Handle,
	double LocalMs, FName DamageType, bool bBlocking, bool bParrying,
	TFunctionRef<void(FName, const TArray<FString>&)> OnGrant)
{
	using EResult = EDreamSkillDefense;
	EResult Result = EResult::Hit;
	if (DamageType == TEXT("Damage.Direct"))
	{
		if (bParrying) { Result = EResult::Parry; }
		else if (bBlocking) { Result = EResult::Block; }
	}
	if (DamageType.IsNone() || !FMath::IsFinite(LocalMs) || LocalMs < 0 || LocalMs >= Action.DurationMs
		|| Handle.ActionId != Action.Id || Action.Id.IsNone() || !Handle.Owner.IsValid()
		|| !Handle.ExecutionId.IsValid() || Handle.Generation == 0 || Handle.Version <= 0) { return Result; }
	if (!Bound.Generation)
	{
		Bound = Handle;
		ReadWindows(Action);
	}
	if (Bound != Handle) { return Result; }

	for (const FWindow& Window : Windows)
	{
		if (DamageType != Window.DamageType || LocalMs < Window.StartMs || LocalMs >= Window.EndMs) { continue; }
		if (Window.Grant.IsNone())
		{
			Result = EResult::Immune;
			continue;
		}

		const FName Grant = Window.Grant;
		if (!Granted.Contains(Grant))
		{
			// Commit before dispatch so a synchronous second attack cannot award it again.
			Granted.Add(Grant);
			TArray<FString> Calls;
			for (const FDreamSkillHandler& Handler : Action.Handlers)
			{
				if (Handler.Event == TEXT("OnGrant") && Handler.Subject == Grant) { Calls.Append(Handler.Calls); }
			}
			OnGrant(Grant, Calls);
		}
		return EResult::Perfect;
	}
	return Result;
}
