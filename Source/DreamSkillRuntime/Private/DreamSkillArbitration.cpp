// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillArbitration.h"

namespace UE::DreamSkill::Arbitration
{
	// Keep the cooked runtime independent of DreamSkillLang. Only these two predicates
	// are intrinsic. A project can provide its own evaluator for other guard expressions.
	static bool Passes(const FDreamSkillArbitration& Frame, const FString& Guard)
	{
		if (Guard.IsEmpty()) return true;
		FStringView Text(Guard);
		Text.TrimStartAndEndInline();
		if (Text.IsEmpty()) return false;
		bool bNegate = false;
		while (Text.StartsWith(TEXT("!")))
		{
			bNegate = !bNegate;
			Text.RightChopInline(1);
			Text.TrimStartInline();
		}
		if (Text.StartsWith(TEXT("(")) && Text.EndsWith(TEXT(")")))
		{
			Text = Text.Mid(1, Text.Len() - 2);
			Text.TrimStartAndEndInline();
		}

		const bool bGrant = Text.StartsWith(TEXT("HasGrant"), ESearchCase::CaseSensitive);
		const bool bTag = Text.StartsWith(TEXT("HasTag"), ESearchCase::CaseSensitive);
		if (!bGrant && !bTag) return Frame.Evaluate && Frame.Evaluate(Guard);

		Text.RightChopInline(bGrant ? 8 : 6);
		Text.TrimStartInline();
		if (!Text.StartsWith(TEXT("(")) || !Text.EndsWith(TEXT(")"))) return false;
		Text = Text.Mid(1, Text.Len() - 2);
		Text.TrimStartAndEndInline();
		if (Text.Contains(TEXT("(")) || Text.Contains(TEXT(")")))
		{
			return Frame.Evaluate && Frame.Evaluate(Guard);
		}
		if (bTag)
		{
			// Unknown tag state must never pass a negative guard.
			if (!Frame.HasTag || !Text.StartsWith(TEXT("Self"), ESearchCase::CaseSensitive)) return false;
			Text.RightChopInline(4);
			Text.TrimStartInline();
			if (!Text.StartsWith(TEXT(","))) return false;
			Text.RightChopInline(1);
			Text.TrimStartInline();
		}
		if (Text.IsEmpty() || Text.Len() >= NAME_SIZE) return false;
		bool bFirst = true;
		for (TCHAR Ch : Text)
		{
			if (Ch == TEXT('.') && !bFirst && bTag)
			{
				bFirst = true;
				continue;
			}
			if (Ch != TEXT('_') && !FChar::IsAlpha(Ch) && (bFirst || !FChar::IsDigit(Ch))) return false;
			bFirst = false;
		}
		if (bFirst) return false;
		const FName Name(Text);
		if (Name.IsNone()) return false;
		const bool bValue = bGrant ? Frame.Action && Frame.Grants.Contains(Name) : Frame.HasTag(Name);
		return bValue != bNegate;
	}

	static bool ValidSource(const FDreamSkillArbitration& Frame)
	{
		if (Frame.Previous < 0 || Frame.Previous > Frame.Now || Frame.Started < 0 || Frame.Started > Frame.Now) return false;
		if (!Frame.Action)
		{
			return Frame.Current == FDreamSkillActionHandle{} &&
				(Frame.State == TEXT("Idle") || Frame.State == TEXT("Hit") || Frame.State == TEXT("Recover"));
		}
		const auto& Handle = Frame.Current;
		if (!Handle.Owner.IsValid() || !Handle.ExecutionId.IsValid() || !Handle.Generation || Handle.Version <= 0 ||
			Handle.ActionId.IsNone() || Handle.ActionId != Frame.Action->Id) return false;
		FString Slot, Action;
		return Frame.State.ToString().Split(TEXT("."), &Slot, &Action) && !Slot.IsEmpty() && Action == Handle.ActionId.ToString();
	}

	enum class EOrder : uint8 { Complete, Branch, Cancel, Interrupt, Death };

	static EOrder Category(FName Trigger, const FDreamSkillWindow* Window)
	{
		if (Trigger == TEXT("Combat.Death")) return EOrder::Death;
		if (Trigger == TEXT("Combat.Stagger")) return EOrder::Interrupt;
		if (Trigger == TEXT("Completed")) return EOrder::Complete;
		if (Trigger == TEXT("Input.Cancel") || (Window && Window->Kind == TEXT("cancel"))) return EOrder::Cancel;
		return EOrder::Branch;
	}

	struct FCandidate
	{
		EOrder Order = EOrder::Complete;
		EDreamSkillPriority Priority = EDreamSkillPriority::Low;
		uint64 Command = 0;
		int64 Open = 0;
		int64 Close = MAX_int64;

		int32 Compare(const FCandidate& Other) const
		{
			if (Order != Other.Order) return Order > Other.Order ? 1 : -1;
			if (Priority != Other.Priority) return Priority > Other.Priority ? 1 : -1;
			if (Command != Other.Command) return Command > Other.Command ? 1 : -1;
			return 0;
		}
	};
}

double FDreamSkillArbitration::ActionTime(int64 At) const
{
	if (PreviousLocalMs < 0) { return double(FMath::Max<int64>(0, At - Started)); }
	if (Now <= Previous) { return LocalMs; }
	const double Alpha = FMath::Clamp(double(At - Previous) / double(Now - Previous), 0.0, 1.0);
	return FMath::Lerp(double(PreviousLocalMs), double(LocalMs), Alpha);
}

FDreamSkillChoice FDreamSkillArbitration::Choose(const TArray<FDreamSkillRoute>& Routes, const FDreamSkillInput& Input) const
{
	using namespace UE::DreamSkill::Arbitration;
	if (!ValidSource(*this)) return {};
	FDreamSkillChoice Choice;
	FCandidate Best;
	TArray<FCandidate, TInlineAllocator<4>> Tied;
	bool bAmbiguous = false;
	for (int32 Index = 0; Index < Routes.Num(); ++Index)
	{
		const FDreamSkillRoute& Route = Routes[Index];
		const FDreamSkillTransition& Edge = Route.Edge;
		if (Route.From != State || Edge.Id.IsNone() || Edge.Target.IsNone() || Edge.Trigger.IsNone()
			|| Edge.Priority > EDreamSkillPriority::Critical) continue;

		FCandidate Item;
		const FDreamSkillWindow* Window = nullptr;
		if (!Edge.Window.IsNone())
		{
			Window = Action ? Action->FindWindow(Edge.Window) : nullptr;
			if (!Window || Window->StartMs < 0 || Window->EndMs <= Window->StartMs || Window->EndMs > Action->DurationMs
				|| Started > MAX_int64 - Window->EndMs) continue;
			Item.Open = Started + Window->StartMs;
			Item.Close = Started + Window->EndMs;
			if (PreviousLocalMs >= 0)
			{
				// Window endpoints are in action time. Input lifetime remains on the input clock.
				// Map the sampled interval back to the first integer tick reaching each boundary.
				if (LocalMs < PreviousLocalMs || LocalMs < Window->StartMs || (PreviousLocalMs >= Window->EndMs &&
					!Input.Commands().ContainsByPredicate([&](const FDreamSkillCommand& Cmd)
					{
						return !Cmd.bTried && Cmd.At == Now && Cmd.Source == Current &&
							Cmd.Trigger == Edge.Trigger && Window->Contains(Cmd.AuthoredLocalMs);
					})))
				{
#if WITH_EDITOR
					if (DebugFiltered) { DebugFiltered(Route, TEXT("OutsideWindow")); }
#endif
					continue;
				}
				auto CrossedAt = [&](int32 Boundary) -> int64
				{
					if (Boundary <= PreviousLocalMs) return Previous;
					if (Boundary > LocalMs) return MAX_int64;
					if (Boundary == LocalMs) return Now;
					const int64 N = LocalMs - PreviousLocalMs;
					const int64 Step = Boundary - PreviousLocalMs;
					const int64 Delta = Now - Previous;
					return Previous + (Delta / N) * Step + ((Delta % N) * Step + N - 1) / N;
				};
				Item.Open = CrossedAt(Window->StartMs);
				Item.Close = CrossedAt(Window->EndMs);
			}
		}

		Item.Order = Category(Edge.Trigger, Window);
		if (bPending && Item.Order < EOrder::Interrupt)
		{
#if WITH_EDITOR
			if (DebugFiltered) { DebugFiltered(Route, TEXT("Pending")); }
#endif
			continue;
		}
		Item.Priority = Edge.Priority;
		if (Item.Order == EOrder::Complete && bCompleted)
		{
			if (Now < Item.Open || Now >= Item.Close) continue;
		}
		else
		{
			// Action completion comes from the host's sampled clock. Hit has no action
			// duration and can instead receive an explicit recovery signal.
			if (Item.Order == EOrder::Complete && State != TEXT("Hit")) continue;
			for (const FDreamSkillCommand& Cmd : Input.Commands())
			{
				if (Cmd.Trigger != Edge.Trigger || Cmd.Source != Current || Cmd.Id <= Item.Command) { continue; }
				// A server-verified sample can recover a missed physical window on this
				// dispatch only. Neither retries nor newly opened sibling windows inherit it.
				const bool bStamped = Window && Cmd.AuthoredLocalMs >= 0 && !Cmd.bTried && Cmd.At == Now;
				const bool bInside = bStamped
					? !bCompleted && Action && Cmd.AuthoredLocalMs <= LocalMs && Window->Contains(Cmd.AuthoredLocalMs) &&
						Input.Matches(Cmd, Previous, Now, 0, MAX_int64)
					: Input.Matches(Cmd, Previous, Now, Item.Open, Item.Close);
				if (bInside
					&& !(Item.Order == EOrder::Interrupt && ImmuneToStagger && ImmuneToStagger(ActionTime(Cmd.At))))
				{
					Item.Command = Cmd.Id;
				}
			}
			if (!Item.Command)
			{
#if WITH_EDITOR
				if (DebugFiltered) { DebugFiltered(Route, TEXT("NoEligibleCommand")); }
#endif
				continue;
			}
		}
		if (!Passes(*this, Edge.Guard))
		{
#if WITH_EDITOR
			if (DebugFiltered) { DebugFiltered(Route, TEXT("Guard")); }
#endif
			continue;
		}
		const int32 Order = Choice.Candidates == 0 ? 1 : Item.Compare(Best);
		++Choice.Candidates;
		if (Order > 0)
		{
			Best = Item;
			Choice.Index = Index;
			Choice.CommandId = Item.Command;
			bAmbiguous = false;
			Tied.Reset();
			Tied.Add(Item);
		}
		else if (!Order)
		{
			// A long frame may cross two disjoint windows for one command. Pick the first
			// opening, but reject any overlap in this rank regardless of route storage order.
			for (const FCandidate& Other : Tied)
			{
				if (Item.Open < Other.Close && Other.Open < Item.Close) bAmbiguous = true;
			}
			Tied.Add(Item);
			if (Item.Open < Best.Open)
			{
				Best = Item;
				Choice.Index = Index;
			}
		}
	}
	if (bAmbiguous)
	{
		Choice.Index = INDEX_NONE;
		Choice.CommandId = 0;
	}
	return Choice;
}
