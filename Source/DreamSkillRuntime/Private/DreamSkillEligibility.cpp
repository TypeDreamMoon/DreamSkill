// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillEligibility.h"
#include "DreamSkillBackend.h"
#include "DreamSkillDefinition.h"

namespace UE::DreamSkill::Eligibility
{
	// Runtime supports a small whitelist of compiled source conditions. Keep string parsing
	// here independent of the uncooked language module.
	static bool Decimal(const FString& Text, double& Out)
	{
		if (Text.IsEmpty()) return false;
		bool bDot = false;
		for (int32 Index = 0; Index < Text.Len(); ++Index)
		{
			const TCHAR Ch = Text[Index];
			if (Ch == TEXT('.') && !bDot && Index > 0 && Index + 1 < Text.Len())
			{
				bDot = true;
			}
			else if (Ch < TEXT('0') || Ch > TEXT('9'))
			{
				return false;
			}
		}
		Out = FCString::Atod(*Text);
		return FMath::IsFinite(Out);
	}

	// Match tokens, allowing whitespace between them but never inside an identifier or operator.
	static bool Matches(const FString& Text, std::initializer_list<const TCHAR*> Parts)
	{
		FStringView Rest(Text);
		for (const TCHAR* Part : Parts)
		{
			Rest.TrimStartInline();
			if (!Rest.StartsWith(Part, ESearchCase::CaseSensitive)) return false;
			Rest.RightChopInline(FCString::Strlen(Part));
		}
		Rest.TrimStartInline();
		return Rest.IsEmpty();
	}

	static bool HasTag(const FDreamSkillContext& Context, const UDreamSkillBackend& Backend, FName Name)
	{
		if (Context.Tags.Contains(Name) || Backend.HasTag(Name)) return true;
		// The context can include names that were never registered with GameplayTags.
		const FString Prefix = Name.ToString() + TEXT(".");
		for (FName Tag : Context.Tags)
		{
			if (Tag.ToString().StartsWith(Prefix, ESearchCase::IgnoreCase)) return true;
		}
		return false;
	}

	static bool HealthGate(const FString& Text)
	{
		return Matches(Text, {TEXT("Caster"), TEXT("."), TEXT("HP"), TEXT("/"), TEXT("Caster"), TEXT("."),
			TEXT("MaxHP"), TEXT("<="), TEXT("0.5")});
	}

	static bool DamageGate(const FString& Text)
	{
		return Matches(Text, {TEXT("Event"), TEXT("."), TEXT("Target"), TEXT("=="), TEXT("Self"), TEXT("&&"),
			TEXT("Event"), TEXT("."), TEXT("FinalDamage"), TEXT(">"), TEXT("0"), TEXT("&&"), TEXT("!"),
			TEXT("HasTag"), TEXT("("), TEXT("Self"), TEXT(","), TEXT("State"), TEXT("."), TEXT("Dead"), TEXT(")")});
	}
}

FName FDreamSkillEligibility::Check(const FDreamSkillDefinition& Skill, const FDreamSkillContext& Context,
	const UDreamSkillBackend& Backend) const
{
	using namespace UE::DreamSkill::Eligibility;
	for (FName Tag : Skill.BlockedTagNames)
	{
		if (HasTag(Context, Backend, Tag)) return TEXT("Blocked");
	}
	for (const FGameplayTag& Tag : Skill.BlockedTags)
	{
		if (!Skill.BlockedTagNames.Contains(Tag.GetTagName()) && HasTag(Context, Backend, Tag.GetTagName())) return TEXT("Blocked");
	}

	for (const auto& Requirement : Skill.Requirements)
	{
		const FString& Text = Requirement.Value;
		if (Requirement.Key == TEXT("Blocked"))
		{
			// Compiled definitions carry a typed list even for unregistered tags. Refuse raw
			// nonempty conditions if that list is absent instead of silently ignoring them.
			if (Skill.BlockedTagNames.IsEmpty() && Skill.BlockedTags.IsEmpty() && !Matches(Text, {TEXT("["), TEXT("]")}))
			{
				return TEXT("UnsupportedRequirement");
			}
		}
		else if (Requirement.Key == TEXT("Target"))
		{
			if (!Matches(Text, {TEXT("Enemy")})) return TEXT("UnsupportedRequirement");
			if (Context.TargetKind != TEXT("Enemy")) return TEXT("Target");
		}
		else if (Requirement.Key == TEXT("MaxDistance"))
		{
			FString Limit = Text.TrimStartAndEnd();
			double MaxCm = 0;
			if (!Limit.RemoveFromEnd(TEXT("cm"), ESearchCase::CaseSensitive) || !Decimal(Limit, MaxCm)) return TEXT("UnsupportedRequirement");
			if (!FMath::IsFinite(Context.DistanceCm) || Context.DistanceCm < 0 || Context.DistanceCm > MaxCm) return TEXT("Distance");
		}
		else if (Requirement.Key == TEXT("When"))
		{
			if (HealthGate(Text))
			{
				if (!FMath::IsFinite(Context.HP) || Context.HP < 0 || !FMath::IsFinite(Context.MaxHP)
					|| Context.MaxHP <= 0 || Context.HP > Context.MaxHP * 0.5) return TEXT("Condition");
			}
			else
			{
				if (!Context.Evaluate || Text.TrimStartAndEnd().IsEmpty()) return TEXT("UnsupportedRequirement");
				if (!Context.Evaluate(Text)) return TEXT("Condition");
			}
		}
		else return TEXT("UnsupportedRequirement");
	}
	return NAME_None;
}

bool FDreamSkillEligibility::FHistory::Remember(FGuid Id)
{
	if (Seen.Contains(Id)) return false;
	if (Arrival.Num() == HistoryCapacity)
	{
		Seen.Remove(Arrival[Oldest]);
		Arrival[Oldest] = Id;
		Oldest = (Oldest + 1) % HistoryCapacity;
	}
	else
	{
		Arrival.Add(Id);
	}
	Seen.Add(Id);
	return true;
}

FName FDreamSkillEligibility::Trigger(const FDreamSkillDefinition& Skill, const FDreamSkillContext& Context,
	const UDreamSkillBackend& Backend, double Roll)
{
	using namespace UE::DreamSkill::Eligibility;
	if (!Skill.bPassive || Skill.SkillId.IsNone()) return TEXT("NotPassive");
	for (const auto& Field : Skill.Trigger)
	{
		if (Field.Key != TEXT("On") && Field.Key != TEXT("When") && Field.Key != TEXT("Chance") && Field.Key != TEXT("Dedup"))
		{
			return TEXT("UnsupportedTrigger");
		}
	}

	const FString* On = Skill.Trigger.Find(TEXT("On"));
	if (!On || On->IsEmpty()) return TEXT("UnsupportedTrigger");
	if (Context.Event.IsNone() || !Context.Event.ToString().Equals(*On, ESearchCase::IgnoreCase)) return TEXT("EventMismatch");
	const FString* Dedup = Skill.Trigger.Find(TEXT("Dedup"));
	if (Dedup)
	{
		if (!Matches(*Dedup, {TEXT("Event"), TEXT("."), TEXT("Id")})) return TEXT("UnsupportedTrigger");
		if (!Context.EventId.IsValid()) return TEXT("InvalidEventId");
		const FHistory* History = SeenEvents.Find(Skill.SkillId);
		if (History && History->Seen.Contains(Context.EventId)) return TEXT("DuplicateEvent");
	}

	if (const FString* When = Skill.Trigger.Find(TEXT("When")))
	{
		if (DamageGate(*When))
		{
			if (!Context.bSelfTarget || !FMath::IsFinite(Context.FinalDamage) || Context.FinalDamage <= 0
				|| HasTag(Context, Backend, TEXT("State.Dead"))) return TEXT("Condition");
		}
		else
		{
			if (!Context.Evaluate || When->TrimStartAndEnd().IsEmpty()) return TEXT("UnsupportedTrigger");
			if (!Context.Evaluate(*When)) return TEXT("Condition");
		}
	}

	double Chance = 1.0;
	const FString* Probability = Skill.Trigger.Find(TEXT("Chance"));
	if (Probability)
	{
		if (!Decimal(Probability->TrimStartAndEnd(), Chance) || Chance > 1.0) return TEXT("UnsupportedTrigger");
		if (!FMath::IsFinite(Roll) || Roll < 0.0 || Roll >= 1.0) return TEXT("InvalidRoll");
	}
	// An extension may have re-entered the host while evaluating the condition.
	if (Dedup && !SeenEvents.FindOrAdd(Skill.SkillId).Remember(Context.EventId)) return TEXT("DuplicateEvent");
	return Probability && Roll >= Chance ? FName(TEXT("Chance")) : NAME_None;
}
