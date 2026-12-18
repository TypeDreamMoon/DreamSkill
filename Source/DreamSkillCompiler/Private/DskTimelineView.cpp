// Copyright DreamMoon. All Rights Reserved.

#include "DskTimelineClock.h"

namespace UE::DreamSkill::Compiler::Timeline
{
	bool FClock::ReadView(const FNode& Group, FDreamSkillAction& Result) const
	{
		// Resolve against the same unrounded frame/marker clock used by gameplay clips.
		FDreamSkillViewSpec Spec;
		Spec.bEnabled = true;
		TMap<FName, const FNode*> Sites;
		auto Reject = [&](const FNode& Node, const FString& Reason)
		{
			return Fail(Issues, Doc, Node, TEXT("DSK4103"), Reason);
		};
		for (int32 Child : Group.Children)
		{
			const FNode& Field = Doc.Nodes[Child];
			if (Field.Kind != ENodeKind::Field || Field.Name.Len() >= NAME_SIZE)
			{
				return Reject(Field, TEXT("Expected a named View assignment."));
			}
			const FName Id(*Field.Name);
			if (Sites.Contains(Id)) { return Reject(Field, TEXT("Duplicate View field: ") + Field.Name); }
			Sites.Add(Id, &Field);
			const FStringView Key(Field.Name);
			const FWords W(Doc, Field.ValueSpan);
			if (Key.Equals(TEXT("Mode")))
			{
				if (W.Num() != 1 || !(W.Word(0, TEXT("World")) || W.Word(0, TEXT("Override"))))
				{
					return Reject(Field, TEXT("View.Mode must be World or Override."));
				}
				Spec.Mode = W.Word(0, TEXT("World")) ? EDreamSkillViewMode::World : EDreamSkillViewMode::Override;
			}
			else if (Key.Equals(TEXT("Enter")) || Key.Equals(TEXT("Return")) || Key.Equals(TEXT("Recover")))
			{
				int32& Time = Id == TEXT("Enter") ? Spec.EnterMs : Id == TEXT("Return") ? Spec.ReturnMs : Spec.RecoverMs;
				if (!Endpoint(Field, Field.ValueSpan, Time)) { return false; }
			}
			else if (Key.Equals(TEXT("Fade")))
			{
				double Ms = 0.;
				if (W.Num() != 1 || !Interval(W[0], Ms) || (Ms > 0. && Ms < 0.5))
				{
					return Reject(Field, TEXT("View.Fade requires a nonnegative duration in ms, s or frames."));
				}
				Spec.FadeMs = int32(FMath::RoundToInt64(Ms));
			}
			else if (Key.Equals(TEXT("Exposure")))
			{
				const int32 Sign = W.Symbol(0, TEXT("-")) ? 1 : 0;
				if (W.Num() != Sign + 1 || !W[Sign].Is(ETokenKind::Number) || !W[Sign].Unit.IsEmpty()
					|| !FMath::IsFinite(W[Sign].Number) || W[Sign].Number > MAX_flt)
				{
					return Reject(Field, TEXT("View.Exposure requires one finite scalar."));
				}
				Spec.Exposure = float(Sign ? -W[Sign].Number : W[Sign].Number);
			}
			else if (Key.Equals(TEXT("HideHUD")) || Key.Equals(TEXT("BlockMove")) || Key.Equals(TEXT("BlockLook")))
			{
				if (W.Num() != 1 || !(W.Word(0, TEXT("true")) || W.Word(0, TEXT("false"))))
				{
					return Reject(Field, TEXT("Expected true or false for View.") + Field.Name);
				}
				const bool bEnabled = W.Word(0, TEXT("true"));
				if (Id == TEXT("HideHUD")) { Spec.bHideHUD = bEnabled; }
				else if (Id == TEXT("BlockMove")) { Spec.bBlockMove = bEnabled; }
				else { Spec.bBlockLook = bEnabled; }
			}
			else { return Reject(Field, TEXT("Unknown View field: ") + Field.Name); }
		}
		for (const TCHAR* Key : { TEXT("Mode"), TEXT("Enter"), TEXT("Return"), TEXT("Recover") })
		{
			if (!Sites.Contains(FName(Key))) { return Reject(Group, FString(TEXT("Missing View.")) + Key); }
		}
		FString Error;
		FName Invalid;
		if (!Spec.Validate(Result.DurationMs, Error, &Invalid))
		{
			const FNode* Field = Sites.FindRef(Invalid);
			return Reject(Field ? *Field : Group, Error);
		}
		Result.View = Spec;
		return true;
	}
}
