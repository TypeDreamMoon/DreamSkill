// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillControls.h"

#include "DreamSkillDefinition.h"

namespace UE::DreamSkill::Controls
{
	static bool ReadScale(const FString& Text, float& Out)
	{
		// Require a complete unitless decimal, including digits on both sides of an optional dot.
		if (Text.IsEmpty() || !Text.IsNumeric() || !FChar::IsDigit(Text[0]) || !FChar::IsDigit(Text[Text.Len() - 1])) { return false; }
		const double Value = FCString::Atod(*Text);
		if (!FMath::IsFinite(Value) || Value < 0.0 || Value > 1.0) { return false; }
		Out = float(Value);
		return true;
	}

	static bool AddEdges(FName Name, TSet<FName>& Out)
	{
		const FString Release = Name.ToString() + TEXT(".Released");
		if (Name.IsNone() || Release.Len() >= NAME_SIZE) { return false; }
		Out.Add(Name);
		Out.Add(FName(*Release));
		return true;
	}

	static bool ReadBlock(const UDreamSkillSet& Set, const FString& Text, TSet<FName>& Out)
	{
		// The timeline preserves whitespace around dots. Keep distinct identifier tokens separate.
		TArray<FString> Parts;
		Text.ParseIntoArray(Parts, TEXT("."), false);
		for (FString& Part : Parts)
		{
			Part.TrimStartAndEndInline();
			if (Part.IsEmpty()) { return false; }
		}
		if (Parts.Num() < 2 || Parts[0] != TEXT("Input")) { return false; }
		const FString Target = FString::Join(Parts, TEXT("."));
		if (Target.Len() >= NAME_SIZE) { return false; }

		TArray<FString> Members;
		const FString* Group = Parts.Num() == 2 ? Set.InputGroups.Find(FName(*Parts[1])) : nullptr;
		if (Group)
		{
			// Refuse a name shared by a group and a command instead of choosing one silently.
			if (Set.Inputs.FindKey(FName(*Target)) || !Group->StartsWith(TEXT("[")) || !Group->EndsWith(TEXT("]"))) { return false; }
			Group->Mid(1, Group->Len() - 2).ParseIntoArray(Members, TEXT(","), false);
			if (Members.IsEmpty()) { return false; }
		}
		else
		{
			Members.Add(Target);
		}

		for (FString& Member : Members)
		{
			Member.TrimStartAndEndInline();
			if (Member.Len() >= NAME_SIZE || !Member.StartsWith(TEXT("Input.")) || Member.EndsWith(TEXT(".Released"))) { return false; }
			const FName Command(*Member);
			if (Out.Contains(Command) || !Set.Inputs.FindKey(Command) || !AddEdges(Command, Out)) { return false; }
		}
		// Multiple physical bindings may feed the same command. Resolve them once at equip time.
		for (const auto& Pair : Set.Inputs)
		{
			if (Out.Contains(Pair.Value) && (Pair.Key.ToString().Contains(TEXT(".")) || !AddEdges(Pair.Key, Out))) { return false; }
		}
		return true;
	}
}

bool FDreamSkillControls::Bind(const UDreamSkillSet& Set, FString& Error)
{
	using namespace UE::DreamSkill::Controls;
	Error.Reset();
	FDreamSkillControls Next;
	for (const auto& Slot : Set.Skills)
	{
		const auto* Skill = Set.FindSkill(Slot.Key);
		if (!Skill)
		{
			Error = FString::Printf(TEXT("Invalid control slot %s."), *Slot.Key.ToString());
			return false;
		}
		for (const auto& Action : Skill->Actions)
		{
			for (const auto& Clip : Action.Clips)
			{
				if (Clip.Track != TEXT("control")) { continue; }
				FRange Range;
				Range.StartMs = Clip.StartMs;
				Range.EndMs = Clip.EndMs;
				const FString Args = Clip.Arguments.TrimStartAndEnd();
				const bool bValidArgs = (Clip.Verb == TEXT("block") && ReadBlock(Set, Args, Range.Blocked))
					|| (Clip.Verb == TEXT("moveScale") && ReadScale(Args, Range.Scale));
				if (!bValidArgs || Clip.bPresentation || Action.bInstant || Range.StartMs < 0
					|| Range.StartMs >= Range.EndMs || Range.EndMs > Action.DurationMs)
				{
					Error = FString::Printf(TEXT("Invalid control in %s.%s [%d, %d) ms: %s %s"),
						*Slot.Key.ToString(), *Action.Id.ToString(), Range.StartMs, Range.EndMs,
						*Clip.Verb.ToString(), *Args);
					return false;
				}
				Next.Ranges.FindOrAdd(FKey(Slot.Key, Action.Id)).Add(MoveTemp(Range));
			}
		}
	}
	*this = MoveTemp(Next);
	return true;
}

bool FDreamSkillControls::IsBlocked(FName Slot, FName Action, int64 LocalMs, FName Trigger) const
{
	const auto* List = Ranges.Find(FKey(Slot, Action));
	return List && List->ContainsByPredicate([&](const FRange& Range)
	{
		return Range.Contains(LocalMs) && Range.Blocked.Contains(Trigger);
	});
}

float FDreamSkillControls::MoveScale(FName Slot, FName Action, int64 LocalMs) const
{
	float Result = 1.f;
	if (const auto* List = Ranges.Find(FKey(Slot, Action)))
	{
		for (const FRange& Range : *List)
		{
			if (Range.Contains(LocalMs)) { Result = FMath::Min(Result, Range.Scale); }
		}
	}
	return Result;
}
