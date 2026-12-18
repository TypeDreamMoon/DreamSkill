// Copyright DreamMoon. All Rights Reserved.

#include "DskTimelineClock.h"

namespace UE::DreamSkill::Compiler::Timeline
{
	bool FClock::ReadSpace(const FNode& Group, FDreamSkillAction& Result) const
	{
		FDreamSkillSpaceSpec Spec;
		Spec.bEnabled = true;
		TSet<FName> Seen;
		auto Reject = [&](const FNode& Node, FString Message)
		{
			return Fail(Issues, Doc, Node, TEXT("DSK4105"), MoveTemp(Message));
		};
		for (int32 Index : Group.Children)
		{
			const FNode& Field = Doc.Nodes[Index];
			if (Field.Kind != ENodeKind::Field || Field.Name.Len() >= NAME_SIZE)
			{
				return Reject(Field, TEXT("Expected a Space field assignment."));
			}
			const FName Id(*Field.Name);
			if (Seen.Contains(Id)) { return Reject(Field, TEXT("Duplicate Space field: ") + Field.Name); }
			Seen.Add(Id);
			const FStringView Key(Field.Name);
			const FWords W(Doc, Field.ValueSpan);
			if (Key.Equals(TEXT("Mode")))
			{
				if (W.Num() != 1 || !(W.Word(0, TEXT("Hybrid")) || W.Word(0, TEXT("Isolated"))))
				{
					return Reject(Field, TEXT("Space.Mode must be Hybrid or Isolated."));
				}
				Spec.Mode = W.Word(0, TEXT("Hybrid")) ? EDreamSkillSpaceMode::Hybrid : EDreamSkillSpaceMode::Isolated;
			}
			else if (Key.Equals(TEXT("Fallback")))
			{
				if (W.Num() != 1 || !(W.Word(0, TEXT("World")) || W.Word(0, TEXT("Short"))))
				{
					return Reject(Field, TEXT("Space.Fallback must be World or Short."));
				}
				Spec.Fallback = W.Word(0, TEXT("World")) ? EDreamSkillSpaceFallback::World : EDreamSkillSpaceFallback::Short;
			}
			else if (Key.Equals(TEXT("Scene")) || Key.Equals(TEXT("Role")))
			{
				if (W.Num() != 1 || !W.Id(0) || W[0].Text.Len() >= NAME_SIZE)
				{
					return Reject(Field, TEXT("Expected one binding name for Space.") + Field.Name);
				}
				if (Id == TEXT("Scene")) { Spec.Scene = FName(*W[0].Text); }
				else { Spec.Role = FName(*W[0].Text); }
			}
			else if (Key.Equals(TEXT("Enter")) || Key.Equals(TEXT("Return")))
			{
				int32& Time = Id == TEXT("Enter") ? Spec.EnterMs : Spec.ReturnMs;
				if (!Endpoint(Field, Field.ValueSpan, Time)) { return false; }
			}
			else if (Key.Equals(TEXT("Width")) || Key.Equals(TEXT("Height"))
				|| Key.Equals(TEXT("BudgetWidth")) || Key.Equals(TEXT("BudgetHeight")))
			{
				if (W.Num() != 1 || !W[0].Is(ETokenKind::Number) || !W[0].Unit.IsEmpty() || !FMath::IsFinite(W[0].Number)
					|| W[0].Number < 1. || W[0].Number > MAX_int32 || W[0].Number != FMath::FloorToDouble(W[0].Number))
				{
					return Reject(Field, TEXT("Expected a positive integer pixel count for Space.") + Field.Name);
				}
				FIntPoint& Size = Id == TEXT("Width") || Id == TEXT("Height") ? Spec.Size : Spec.BudgetSize;
				if (Id == TEXT("Width") || Id == TEXT("BudgetWidth")) { Size.X = int32(W[0].Number); }
				else { Size.Y = int32(W[0].Number); }
			}
			else { return Reject(Field, TEXT("Unknown Space field: ") + Field.Name); }
		}
		for (const TCHAR* Name : { TEXT("Mode"), TEXT("Scene"), TEXT("Role"), TEXT("Enter"), TEXT("Return") })
		{
			if (!Seen.Contains(FName(Name))) { return Reject(Group, FString(TEXT("Missing Space.")) + Name); }
		}
		Result.Space = Spec;
		return true;
	}
}
