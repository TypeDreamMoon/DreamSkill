// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillPair.h"
#include "DreamSkillDefinition.h"

bool FDreamSkillPairSpec::Validate(const FDreamSkillAction& Action, FString& Error, FName* OutField) const
{
	Error.Reset();
	if (OutField) { *OutField = NAME_None; }
	if (!bEnabled) { return true; }
	auto Reject = [&](FName Field, const FString& Reason)
	{
		if (OutField) { *OutField = Field; }
		Error = TEXT("Interaction.") + Field.ToString() + TEXT(": ") + Reason;
		return false;
	};
	if (Action.bInstant || Action.DurationMs <= 0) { return Reject(TEXT("Duration"), TEXT("Expected a timed action.")); }
	if (Initiator.IsNone()) { return Reject(TEXT("Initiator"), TEXT("Missing initiating role.")); }
	if (Receiver.IsNone() || Receiver == Initiator) { return Reject(TEXT("Receiver"), TEXT("Expected two different participants.")); }
	auto Participant = [&](FName Field, FName Name, FName Source)
	{
		const auto* Role = Action.RoleDeclarations.Find(Name);
		const auto* Symbol = Action.Roles.Find(Name);
		if (!Role || !Role->bExplicit || Role->Name != Name || Role->Kind != EDreamSkillRoleKind::Object || Role->Source != Source
			|| Role->Timing != EDreamSkillRoleTiming::Cast || Role->Access != EDreamSkillRoleAccess::Write
			|| Role->Loss != EDreamSkillRoleLoss::Abort || Role->MinCount != 1 || Role->MaxCount != 1 || (Symbol && *Symbol != Source))
		{
			return Reject(Field, FString::Printf(TEXT("Declare %s = Object(%s, Timing = Cast, Access = Write, Loss = Abort) in this action with Min = Max = 1."),
				*Name.ToString(), *Source.ToString()));
		}
		return true;
	};
	if (!Participant(TEXT("Initiator"), Initiator, TEXT("Self")) || !Participant(TEXT("Receiver"), Receiver, TEXT("Target"))) { return false; }
	for (const auto& Entry : Action.RoleDeclarations)
	{
		const auto& Role = Entry.Value;
		if (Entry.Key != Initiator && Entry.Key != Receiver && Role.bExplicit && Role.Access == EDreamSkillRoleAccess::Write
			&& (Role.Source == TEXT("Self") || Role.Source == TEXT("Target")) && Role.Kind == EDreamSkillRoleKind::Object)
		{
			return Reject(Entry.Key, TEXT("Another role already owns this participant."));
		}
	}

	if (Effect.IsNone()) { return Reject(TEXT("Effect"), TEXT("Missing commit effect.")); }
	if (InitiatorPose.IsNone()) { return Reject(TEXT("InitiatorPose"), TEXT("Missing initiating pose.")); }
	if (ReceiverPose.IsNone()) { return Reject(TEXT("ReceiverPose"), TEXT("Missing receiving pose.")); }
	if (FromBone.IsNone()) { return Reject(TEXT("FromBone"), TEXT("Missing source bone.")); }
	if (ToBone.IsNone()) { return Reject(TEXT("ToBone"), TEXT("Missing destination bone.")); }
	if (!FMath::IsFinite(DistanceCm) || DistanceCm <= 0.f) { return Reject(TEXT("Distance"), TEXT("Expected a positive separation.")); }
	if (!FMath::IsFinite(MaxDistanceCm) || MaxDistanceCm < DistanceCm) { return Reject(TEXT("MaxDistance"), TEXT("Must be at least Distance.")); }
	if (!FMath::IsFinite(MaxHeightCm) || MaxHeightCm < 0.f) { return Reject(TEXT("MaxHeight"), TEXT("Expected a nonnegative height tolerance.")); }
	if (!FMath::IsFinite(TravelCm) || TravelCm < 0.f) { return Reject(TEXT("Travel"), TEXT("Expected a nonnegative travel distance.")); }

	int32 Previous = 0;
	for (const FName Key : { FName(TEXT("Align")), FName(TEXT("Contact")), FName(TEXT("Commit")), FName(TEXT("Release")) })
	{
		const int32* Time = Action.Markers.Find(Key);
		if (!Time) { return Reject(Key, TEXT("Missing synchronization marker.")); }
		if (*Time <= Previous || *Time >= Action.DurationMs)
		{
			return Reject(Key, TEXT("Expected 0 < Align < Contact < Commit < Release < Duration in milliseconds."));
		}
		Previous = *Time;
	}
	if (!Action.Handlers.IsEmpty()) { return Reject(Action.Handlers[0].Event, TEXT("Interaction owns effect dispatch.")); }
	if (!Action.HitEvents.IsEmpty()) { return Reject(TEXT("hit"), TEXT("Interaction owns contact and commit.")); }
	if (!Action.Motions.IsEmpty()) { return Reject(TEXT("motion"), TEXT("Interaction owns alignment and travel.")); }
	for (const auto& Clip : Action.Clips)
	{
		// Blocking and arbitrary sequences can move either actor even on a presentation track.
		const bool bVisual = Clip.bPresentation && (Clip.Track == TEXT("camera") || Clip.Track == TEXT("light")
			|| Clip.Track == TEXT("mask") || Clip.Track == TEXT("vfx") || Clip.Track == TEXT("audio") || Clip.Track == TEXT("ui"));
		if (!bVisual && Clip.Track != TEXT("combo") && Clip.Track != TEXT("cancel"))
		{
			return Reject(Clip.Track, TEXT("This track competes with the paired action."));
		}
	}
	return true;
}
