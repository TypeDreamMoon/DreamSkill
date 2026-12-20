// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillDefinition.h"
#include "DreamSkillIdentifier.h"

namespace UE::DreamSkill::Definition
{
	static bool ValidRoles(const TMap<FName, FDreamSkillRoleDeclaration>& Roles, FString& Error)
	{
		for (const auto& Pair : Roles)
		{
			if (Pair.Key != Pair.Value.Name)
			{
				Error = Pair.Value.Diagnostic(TEXT("Declaration key differs from role name."));
				return false;
			}
			if (Pair.Value.bExplicit && !Pair.Value.Validate(Error)) { return false; }
		}
		return true;
	}

	static bool Fail(FString& Error, const FString& Path, const TCHAR* Reason)
	{
		Error = Path + TEXT(": ") + Reason;
		return false;
	}

	static bool ValidCost(const TMap<FName, float>& Values)
	{
		for (const auto& Pair : Values)
		{
			if (Pair.Key.IsNone() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.f) { return false; }
		}
		return true;
	}

	static bool ValidHit(const FDreamSkillHitDefinition& Hit)
	{
		if (Hit.Samples < 1 || Hit.RepeatIntervalMs < 0) { return false; }
		const bool bRadius = FMath::IsFinite(Hit.RadiusCm) && Hit.RadiusCm > 0.f;
		switch (Hit.Shape)
		{
		case EDreamSkillHitShape::Sphere:
			return bRadius && (Hit.Origin.IsNone() != Hit.Socket.IsNone());
		case EDreamSkillHitShape::Box:
			return !Hit.Socket.IsNone() && !Hit.HalfExtentCm.ContainsNaN() && Hit.HalfExtentCm.GetMin() > 0.0;
		case EDreamSkillHitShape::Capsule:
			return !Hit.Socket.IsNone() && bRadius && FMath::IsFinite(Hit.HalfHeightCm) && Hit.HalfHeightCm >= Hit.RadiusCm;
		case EDreamSkillHitShape::SocketSweep:
			return bRadius && !Hit.From.IsNone() && !Hit.To.IsNone() && Hit.From != Hit.To;
		default:
			return false;
		}
	}

	static bool CheckMotion(const FDreamSkillAction& Action, const FString& Path, FString& Error)
	{
		using ESource = EDreamSkillMotionSource;
		for (int32 I = 0; I < Action.Motions.Num(); ++I)
		{
			const FDreamSkillMotion& Motion = Action.Motions[I];
			if (Motion.StartMs < 0 || Motion.EndMs <= Motion.StartMs || Motion.EndMs > Action.DurationMs
				|| Motion.Axes < 1 || Motion.Axes > 15 || Motion.Source > ESource::RootMotionSource
				|| !FMath::IsFinite(Motion.DistanceCm) || Motion.DistanceCm < 0.f
				|| !FMath::IsFinite(Motion.StopDistanceCm) || Motion.StopDistanceCm < 0.f
				|| (Motion.Source != ESource::RootMotion && Motion.Target.IsNone()))
			{
				return Fail(Error, Path, TEXT("Invalid movement interval, axes, target or distance."));
			}
			for (int32 J = 0; J < I; ++J)
			{
				const FDreamSkillMotion& Other = Action.Motions[J];
				if ((Motion.Axes & Other.Axes) == 0 || Motion.StartMs >= Other.EndMs || Motion.EndMs <= Other.StartMs) { continue; }
				const bool bWarpPair = (Motion.Source == ESource::Warp && Other.Source == ESource::RootMotion)
					|| (Motion.Source == ESource::RootMotion && Other.Source == ESource::Warp);
				if (!bWarpPair)
				{
					return Fail(Error, Path, TEXT("Overlapping movement requests control the same axis."));
				}
			}
		}
		return true;
	}

	static bool ValidDestination(const FDreamSkillDefinition& Skill, FName Name, const UDreamSkillSet* Set)
	{
		if (Name == TEXT("End")) { return true; }
		FString Slot, Action;
		if (!Name.ToString().Split(TEXT("."), &Slot, &Action))
		{
			return Skill.FindAction(Name) != nullptr;
		}
		if (!IsIdentifier(Slot) || !IsIdentifier(Action) || Action.Equals(TEXT("End"), ESearchCase::IgnoreCase)) { return false; }
		if (!Set) { return true; }
		const FDreamSkillDefinition* Other = Set->FindSkill(FName(*Slot));
		return Other && Other->FindAction(FName(*Action));
	}

	static bool CheckTransitions(const FDreamSkillDefinition& Skill, const FDreamSkillAction& Action, const FString& Path,
		const UDreamSkillSet* Set, FString& Error)
	{
		TSet<FName> Ids;
		for (const FDreamSkillTransition& Edge : Action.Transitions)
		{
			const FString EdgePath = Path + TEXT(".") + Edge.Id.ToString();
			if (!ValidDestination(Skill, Edge.Target, Set) || (!Edge.Fallback.IsNone() && !ValidDestination(Skill, Edge.Fallback, Set)))
			{
				return Fail(Error, EdgePath, TEXT("Unknown target or fallback action."));
			}
			if (Set) { continue; }
			if (!IsIdentifier(Edge.Id.ToString()) || Ids.Contains(Edge.Id) || Edge.Trigger.IsNone() || Edge.Priority > EDreamSkillPriority::Critical)
			{
				return Fail(Error, EdgePath, TEXT("Invalid or duplicate transition ID, trigger or priority."));
			}
			Ids.Add(Edge.Id);
			if (!Edge.Window.IsNone() && !Action.FindWindow(Edge.Window))
			{
				return Fail(Error, EdgePath, TEXT("Missing window on the source action."));
			}
			if (Action.bInstant && (Edge.Trigger != TEXT("Completed") || Edge.Target != TEXT("End") || !Edge.Fallback.IsNone()))
			{
				return Fail(Error, EdgePath, TEXT("An instant action may only complete directly to End."));
			}
		}
		return true;
	}
}

const FDreamSkillWindow* FDreamSkillAction::FindWindow(FName WindowId) const
{
	return Windows.FindByPredicate([WindowId](const FDreamSkillWindow& Window) { return Window.Id == WindowId; });
}

const FDreamSkillHitDefinition* FDreamSkillDefinition::FindHit(FName HitId) const
{
	return Hits.FindByPredicate([HitId](const FDreamSkillHitDefinition& Hit) { return Hit.Id == HitId; });
}

const FDreamSkillAction* FDreamSkillDefinition::FindAction(FName ActionId) const
{
	return Actions.FindByPredicate([ActionId](const FDreamSkillAction& Action) { return Action.Id == ActionId; });
}

bool FDreamSkillDefinition::Validate(FString& Error) const
{
	using namespace UE::DreamSkill::Definition;
	Error.Reset();
	const FString Name = SkillId.ToString();
	if (!IsIdentifier(Name) || Version <= 0) { return Fail(Error, Name, TEXT("Expected a skill ID and a positive version.")); }
	if (CooldownMs < 0 || !ValidCost(Cost)) { return Fail(Error, Name, TEXT("Invalid cooldown or skill cost.")); }
	if (Entry.IsNone() || !FindAction(Entry)) { return Fail(Error, Name, TEXT("Entry does not resolve to an action.")); }

	TSet<FName> HitIds;
	for (const FDreamSkillHitDefinition& Hit : Hits)
	{
		if (!IsIdentifier(Hit.Id.ToString()) || HitIds.Contains(Hit.Id) || !ValidHit(Hit))
		{
			return Fail(Error, Name + TEXT(".") + Hit.Id.ToString(), TEXT("Invalid or duplicate hit ID, geometry or sampling settings."));
		}
		HitIds.Add(Hit.Id);
	}
	TSet<FName> ActionIds;
	for (const FDreamSkillAction& Action : Actions)
	{
		const FString Path = Name + TEXT(".") + Action.Id.ToString();
		if (!IsIdentifier(Action.Id.ToString()) || Action.Id == TEXT("End") || ActionIds.Contains(Action.Id))
		{
			return Fail(Error, Path, TEXT("Invalid, reserved or duplicate action ID."));
		}
		ActionIds.Add(Action.Id);
		if (!ValidRoles(Action.RoleDeclarations, Error)) { return false; }
		if (Action.Space.bEnabled && !Action.Space.Validate(Action, Error))
		{
			Error = Path + TEXT(".") + Error;
			return false;
		}
		if (Action.CameraRig.bEnabled)
		{
			if (!Action.View.bEnabled) { return Fail(Error, Path, TEXT("CameraRig requires a View.")); }
			if (!Action.Stage.IsEmpty() || Action.Clips.ContainsByPredicate([](const FDreamSkillClip& Clip) { return Clip.Track == TEXT("camera"); }))
			{
				return Fail(Error, Path, TEXT("CameraRig cannot share a camera with Stage or a camera track."));
			}
			if (!Action.CameraRig.Validate(Action.View.RecoverMs, Error)) { Error = Path + TEXT(".") + Error; return false; }
		}
		if (Action.View.bEnabled)
		{
			if (Action.bInstant || Action.Pair.bEnabled) { return Fail(Error, Path, TEXT("View conflicts with Instant or Interaction.")); }
			if (!Action.View.Validate(Action.DurationMs, Error)) { Error = Path + TEXT(".") + Error; return false; }
			for (const auto& Clip : Action.Clips)
			{
				if (Clip.bPresentation && (Clip.Track != TEXT("camera") || Clip.Verb == TEXT("shake")))
				{
					return Fail(Error, Path, TEXT("View accepts camera presentation only."));
				}
			}
		}
		TSet<FName> EffectIds;
		for (const FDreamSkillEffect& Effect : Action.Effects)
		{
			if (EffectIds.Contains(Effect.Id)) { return Fail(Error, Path + TEXT(".Effects.") + Effect.Id.ToString(), TEXT("Duplicate effect ID.")); }
			if (!Effect.Validate(Action, Error)) { Error = Path + TEXT(".") + Error; return false; }
			EffectIds.Add(Effect.Id);
		}
		if (Action.bInstant && !Action.Tracks.IsEmpty())
		{
			return Fail(Error, Path + TEXT(".Tracks"), TEXT("Instant actions cannot contain tracks."));
		}
		TSet<FName> TrackIds;
		for (const FDreamSkillTrack& Track : Action.Tracks)
		{
			if (TrackIds.Contains(Track.Id)) { return Fail(Error, Path + TEXT(".Tracks.") + Track.Id.ToString(), TEXT("Duplicate track ID.")); }
			if (!Track.Validate(Action.DurationMs, Error)) { Error = Path + TEXT(".") + Error; return false; }
			TrackIds.Add(Track.Id);
		}
		if (Action.Pair.bEnabled && bPassive) { return Fail(Error, Path, TEXT("Interaction cannot be passive.")); }
		if (Action.Pair.bEnabled && !Action.Pair.Validate(Action, Error))
		{
			Error = Path + TEXT(".") + Error;
			return false;
		}
		if (Action.bInstant ? Action.DurationMs != 0 || !Action.Windows.IsEmpty() : Action.DurationMs <= 0)
		{
			return Fail(Error, Path, TEXT("Expected a positive duration in ms or an instant action with no timeline."));
		}
		if (!ValidCost(Action.Cost)) { return Fail(Error, Path, TEXT("Invalid action cost.")); }
		TSet<FName> WindowIds;
		for (const FDreamSkillWindow& Window : Action.Windows)
		{
			if (!IsIdentifier(Window.Id.ToString()) || WindowIds.Contains(Window.Id)
				|| Window.StartMs < 0 || Window.EndMs <= Window.StartMs || Window.EndMs > Action.DurationMs)
			{
				return Fail(Error, Path + TEXT(".") + Window.Id.ToString(), TEXT("Invalid or duplicate window. Require 0 <= start < end <= duration in ms."));
			}
			WindowIds.Add(Window.Id);
		}
		TSet<FName> EventIds;
		for (const FDreamSkillHitEvent& Event : Action.HitEvents)
		{
			const bool bPoint = Event.EndMs == INDEX_NONE;
			if (Action.bInstant || !HitIds.Contains(Event.Hit) || Event.StartMs < 0 || Event.StartMs > Action.DurationMs
				|| (bPoint ? Event.EveryMs != 0 : Event.EveryMs < 0 || Event.EndMs <= Event.StartMs || Event.EndMs > Action.DurationMs)
				|| (!Event.Id.IsNone() && (!IsIdentifier(Event.Id.ToString()) || EventIds.Contains(Event.Id))))
			{
				return Fail(Error, Path + TEXT(".") + Event.Hit.ToString(), TEXT("Invalid hit reference, event ID or sampling interval."));
			}
			if (!Event.Id.IsNone()) { EventIds.Add(Event.Id); }
		}
		if (!CheckMotion(Action, Path, Error)) { return false; }
		if (!CheckTransitions(*this, Action, Path, nullptr, Error)) { return false; }
	}
	return true;
}

bool UDreamSkillSet::IsBackendName(FName Name)
{
	return UE::DreamSkill::Definition::IsIdentifier(Name.ToString());
}

const FDreamSkillDefinition* UDreamSkillSet::FindSkill(FName Slot) const
{
	const auto* Asset = Skills.Find(Slot);
	return Asset && IsValid(Asset->Get()) ? &(*Asset)->Definition : nullptr;
}

bool UDreamSkillSet::Validate(FString& Error) const
{
	using namespace UE::DreamSkill::Definition;
	Error.Reset();
	const FString Path = SetId.ToString();
	if (!Backend.IsNone() && !IsBackendName(Backend))
	{
		return Fail(Error, Path + TEXT(".Backend"), TEXT("Expected a backend identifier."));
	}
	if (!ValidRoles(RoleDeclarations, Error)) { return false; }
	if (!IsIdentifier(Path) || Version <= 0 || FrameRate <= 0 || InputBufferMs < 0 || Skills.IsEmpty())
	{
		return Fail(Error, Path, TEXT("Expected set ID, positive version and frame rate, nonnegative input buffer and equipped skills."));
	}
	for (const auto& Pair : Skills)
	{
		const FString Slot = Path + TEXT(".") + Pair.Key.ToString();
		const FDreamSkillDefinition* Skill = FindSkill(Pair.Key);
		if (!IsIdentifier(Pair.Key.ToString()) || !Skill) { return Fail(Error, Slot, TEXT("Invalid or empty skill slot.")); }
		if (!Skill->Validate(Error)) { Error = Slot + TEXT(": ") + Error; return false; }
		for (const FDreamSkillAction& Action : Skill->Actions)
		{
			if (Action.CameraRig.bEnabled)
			{
				const FString State = Pair.Key.ToString() + TEXT(".") + Action.Id.ToString();
				if (State.Len() >= NAME_SIZE || Stages.Contains(FName(*State)))
				{
					return Fail(Error, State, TEXT("Invalid CameraRig path or conflicting stage asset."));
				}
			}
			if (!CheckTransitions(*Skill, Action, Slot + TEXT(".") + Action.Id.ToString(), this, Error)) { return false; }
		}
	}
	return true;
}
