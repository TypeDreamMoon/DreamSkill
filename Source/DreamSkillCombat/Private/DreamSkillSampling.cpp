// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSampling.h"
#include <cmath>

bool FDreamSkillSampling::Build(const FDreamSkillDefinition& Skill, const FDreamSkillAction& Action,
	TArray<FDreamSkillHitSample>& Out, FString& Error)
{
	// Bound eager expansion even when the authored sample count or duration approaches MAX_int32.
	constexpr int32 MaxSamples = 65536;
	Error.Reset();
	TArray<FDreamSkillHitSample> Schedule;
	for (int32 EventIndex = 0; EventIndex < Action.HitEvents.Num(); ++EventIndex)
	{
		const FDreamSkillHitEvent& Event = Action.HitEvents[EventIndex];
		const FDreamSkillHitDefinition* Hit = Skill.FindHit(Event.Hit);
		const bool bPoint = Event.EndMs == INDEX_NONE;
		if (!Hit || Event.Hit.IsNone() || Hit->Samples < 1 || Hit->RepeatIntervalMs < 0
			|| Action.bInstant || Event.StartMs < 0 || Event.StartMs > Action.DurationMs
			|| (bPoint ? Event.EveryMs != 0 : Event.EveryMs < 0 || Event.EndMs <= Event.StartMs || Event.EndMs > Action.DurationMs))
		{
			Error = FString::Printf(TEXT("%s.HitEvents[%d] (%s): invalid hit reference or sampling parameters."),
				*Action.Id.ToString(), EventIndex, *Event.Hit.ToString());
			return false;
		}

		const int32 Span = bPoint ? 0 : Event.EndMs - Event.StartMs;
		const int32 Count = bPoint ? 1 : (Event.EveryMs > 0 ? 1 + (Span - 1) / Event.EveryMs : Hit->Samples);
		const bool bClose = !bPoint && Hit->Shape == EDreamSkillHitShape::SocketSweep;
		if (Count > MaxSamples - Schedule.Num() - int32(bClose))
		{
			Error = FString::Printf(TEXT("%s.HitEvents[%d]: action exceeds %d scheduled hit samples."),
				*Action.Id.ToString(), EventIndex, MaxSamples);
			return false;
		}

		for (int32 I = 0; I < Count; ++I)
		{
			// Index each sample directly. The bounded integer numerator fits exactly in a double.
			const double AtMs = Event.EveryMs > 0
				? Event.StartMs + double(I) * Event.EveryMs
				: (double(Event.StartMs) * Count + double(I) * Span) / Count;
			Schedule.Add({EventIndex, AtMs, false});
		}
		if (bClose) { Schedule.Add({EventIndex, double(Event.EndMs), true}); }
	}

	Schedule.Sort([](const FDreamSkillHitSample& A, const FDreamSkillHitSample& B)
	{
		if (A.AtMs != B.AtMs) { return A.AtMs < B.AtMs; }
		if (A.bClosing != B.bClosing) { return A.bClosing; }
		return A.EventIndex < B.EventIndex;
	});
	Out = MoveTemp(Schedule);
	return true;
}

static bool ValidHitContact(int32 EventIndex, uint64 TargetId, double AtMs)
{
	return EventIndex >= 0 && TargetId != 0 && FMath::IsFinite(AtMs) && AtMs >= 0. && AtMs <= MAX_int32;
}

bool FDreamSkillSampling::Eligible(int32 EventIndex, uint64 TargetId, double AtMs, int32 RepeatIntervalMs) const
{
	if (!ValidHitContact(EventIndex, TargetId, AtMs) || RepeatIntervalMs < 0) { return false; }
	const double* Last = LastContactMs.Find({EventIndex, TargetId});
	if (!Last) { return true; }
	// Adding an integer interval to a rounded fraction can land one double above the next sample.
	return RepeatIntervalMs > 0 && AtMs >= std::nextafter(*Last + RepeatIntervalMs, 0.);
}

void FDreamSkillSampling::Confirm(int32 EventIndex, uint64 TargetId, double AtMs)
{
	if (!ValidHitContact(EventIndex, TargetId, AtMs)) { return; }
	double& Last = LastContactMs.FindOrAdd({EventIndex, TargetId}, AtMs);
	Last = FMath::Max(Last, AtMs);
}
