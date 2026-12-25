// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillNetComponent.h"
#include "GameFramework/Actor.h"

bool UDreamSkillNetComponent::ProfileCurrent() const
{
	return IsValid(Profile) && Profile->Version == ProfileVersion && Profile->Fingerprint == ProfileFingerprint;
}

FDreamSkillNetCursor UDreamSkillNetComponent::PresentationCursor() const
{
	FDreamSkillNetCursor Cursor;
	if (!Visible.Session.IsValid() || Visible.Contract != LocalContract || !ProfileCurrent() || !GetWorld()) { return Cursor; }
	Cursor.State = Visible.State;
	Cursor.Slot = Visible.Slot;
	Cursor.Action = Visible.Action;
	Cursor.LocalMs = Visible.LocalMs;
	const int64 Now = ServerTime();
	int64 At = Visible.ServerMs;
	const auto FindAction = [this](FName Slot, FName Action)
	{
		const auto* Skill = Profile->FindSkill(Slot);
		return Skill ? Skill->FindAction(Action) : nullptr;
	};
	const auto* Source = FindAction(Cursor.Slot, Cursor.Action);
	// Never infer a completion, a death, or a restart during a replication gap.
	auto Sample = [&](int64 Stamp)
	{
		if (!Source) { return 0; }
		const int64 Extra = FMath::Clamp<int64>(Stamp - At, 0, 250);
		return int32(FMath::Min<int64>(Source->DurationMs, Cursor.LocalMs + Extra));
	};
	const bool bOwner = GetOwner() && (GetNetMode() == NM_Standalone || GetOwner()->HasLocalNetOwner());
	if (bOwner && Pending.Num() && !bClosing)
	{
		// Map storage can recycle removed entries. Replay in send order, not container order.
		TArray<uint32, TInlineAllocator<32>> Order;
		for (const auto& Pair : Pending) { Order.Add(Pair.Key); }
		Order.Sort();
		Cursor.Unresolved = Order.Num();
		for (uint32 Seq : Order)
		{
			const FLocal& Local = Pending.FindChecked(Seq);
			if (Local.Revision != Visible.Revision || !Bindings.IsValidIndex(Local.Binding) ||
				Now - Local.At >= 2000 || Cursor.State == TEXT("Dead") || Cursor.State == TEXT("Recover") ||
				Cursor.State == TEXT("Hit")) { continue; }
			const FName Mapped = Profile->Inputs.FindRef(Bindings[Local.Binding]);
			const FName Trigger = Local.ReleaseOf ? FName(*(Mapped.ToString() + TEXT(".Released"))) : Mapped;
			const int32 LocalTime = Sample(Local.At);
			if (Source && (LocalTime >= Source->DurationMs || InputControls.IsBlocked(Cursor.Slot, Cursor.Action, LocalTime, Trigger))) { continue; }
			const FDreamSkillTransition* Edge = nullptr;
			bool bUncertain = false;
			for (const auto& Route : Profile->Routes)
			{
				const auto& Candidate = Route.Edge;
				if (Route.From != Cursor.State || Candidate.Trigger != Trigger) { continue; }
				if (!Candidate.Window.IsNone())
				{
					const auto* Window = Source ? Source->FindWindow(Candidate.Window) : nullptr;
					if (!Window || !Window->Contains(LocalTime)) { continue; }
				}
				// Server-only conditions or conflicting routes need a server choice.
				if (!Candidate.Guard.IsEmpty() || Edge) { bUncertain = true; break; }
				Edge = &Candidate;
			}
			if (bUncertain || !Edge) { continue; }
			FString Slot, Action;
			if (!Edge->Target.ToString().Split(TEXT("."), &Slot, &Action)) { continue; }
			const FName NextSlot(*Slot), NextAction(*Action);
			const auto* Target = FindAction(NextSlot, NextAction);
			if (!Target || Target->bInstant || Target->DurationMs <= 0) { continue; }
			Source = Target;
			Cursor.Slot = NextSlot;
			Cursor.Action = NextAction;
			Cursor.State = Edge->Target;
			Cursor.Prediction = Local.Id;
			Cursor.LocalMs = 0;
			At = Local.At;
			++Cursor.Replayed;
		}
	}
	Cursor.LocalMs = Sample(Now);
	return Cursor;
}
