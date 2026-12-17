// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillMontageBuilder.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"

namespace UE::DreamSkill::MontageBuilder
{
	static bool SectionRange(const UAnimMontage& Montage, FDreamSkillBoundLayer& Bound, FString& Error)
	{
		const float Length = Montage.GetPlayLength();
		if (!FMath::IsFinite(Length) || Length <= 0.f || !FMath::IsFinite(Montage.RateScale) || Montage.RateScale <= 0.f
			|| Montage.CompositeSections.IsEmpty())
		{
			Error = TEXT("Expected a nonempty montage with a positive rate and a playable section.");
			return false;
		}

		TSet<FName> Names;
		Bound.EndSeconds = Length;
		float PreviousEnd = 0.f;
		for (int32 Index = 0; Index < Montage.CompositeSections.Num(); ++Index)
		{
			const FName Name = Montage.CompositeSections[Index].SectionName;
			float Start, End;
			Montage.GetSectionStartAndEndTime(Index, Start, End);
			if (Name.IsNone() || Names.Contains(Name) || !FMath::IsFinite(Start) || !FMath::IsFinite(End)
				|| !FMath::IsNearlyEqual(Start, PreviousEnd) || End <= Start || End > Length)
			{
				Error = FString::Printf(TEXT("Invalid or duplicate montage section '%s'."), *Name.ToString());
				return false;
			}
			Names.Add(Name);
			PreviousEnd = End;
			if (Name == Bound.Layer.Section)
			{
				Bound.StartSeconds = Start;
				Bound.EndSeconds = End;
			}
		}
		if (!Bound.Layer.Section.IsNone() && !Names.Contains(Bound.Layer.Section))
		{
			Error = FString::Printf(TEXT("Montage does not contain section '%s'."), *Bound.Layer.Section.ToString());
			return false;
		}
		return true;
	}

	// Read authored markers on the selected track. Montage.MarkerData is a derived cache
	// for the sync slot, which need not be this slot and may have no sync group.
	static bool ReadMarkers(const FAnimSegment& Segment, const UAnimSequence& Sequence, FDreamSkillBoundLayer& Bound, FString& Error)
	{
		const double Rate = Segment.GetValidPlayRate();
		const double Period = (Segment.AnimEndTime - Segment.AnimStartTime) / FMath::Abs(Rate);
		for (const FAnimSyncMarker& Marker : Sequence.AuthoredSyncMarkers)
		{
			if (Marker.MarkerName.IsNone() || !FMath::IsFinite(Marker.Time))
			{
				Error = TEXT("Invalid animation sync marker.");
				return false;
			}
			// The first sampled endpoint belongs to this segment, the last to the next one.
			if (Rate > 0 ? Marker.Time < Segment.AnimStartTime || Marker.Time >= Segment.AnimEndTime
				: Marker.Time <= Segment.AnimStartTime || Marker.Time > Segment.AnimEndTime) { continue; }

			const double Offset = Rate > 0 ? Marker.Time - Segment.AnimStartTime : Segment.AnimEndTime - Marker.Time;
			const double First = Segment.StartPos + Offset / FMath::Abs(Rate);
			// Jump over complete source loops that precede the selected section. A second
			// occurrence in the playable range is already ambiguous, regardless of loop count.
			const double Loop = FMath::Max(0.0, FMath::CeilToDouble((Bound.StartSeconds - First - UE_SMALL_NUMBER) / Period));
			for (int32 I = 0; I < 2 && Loop + I < Segment.LoopingCount; ++I)
			{
				const float Position = static_cast<float>(First + (Loop + I) * Period);
				if (Position >= Bound.EndSeconds) { break; }
				if (Bound.Markers.Contains(Marker.MarkerName))
				{
					Error = FString::Printf(TEXT("Ambiguous sync marker '%s' in slot '%s'."), *Marker.MarkerName.ToString(), *Bound.Layer.Slot.ToString());
					return false;
				}
				Bound.Markers.Add(Marker.MarkerName, FMath::Max(Position, Bound.StartSeconds));
			}
		}
		return true;
	}

	static bool ValidateTrack(const FSlotAnimationTrack& Track, const USkeleton& Skeleton, FDreamSkillBoundLayer& Bound, FString& Error)
	{
		const bool bSelected = Track.SlotName == Bound.Layer.Slot;
		bool bIntersects = false;
		for (const auto& Segment : Track.AnimTrack.AnimSegments)
		{
			const auto* Sequence = Cast<UAnimSequence>(Segment.GetAnimReference());
			if (!IsValid(Sequence) || Sequence->GetSkeleton() != &Skeleton)
			{
				Error = FString::Printf(TEXT("Slot '%s' needs sequences on the bound skeleton."), *Track.SlotName.ToString());
				return false;
			}
			const float Rate = Sequence->RateScale * Segment.AnimPlayRate;
			if (!FMath::IsFinite(Rate) || FMath::IsNearlyZero(Rate) || Segment.LoopingCount <= 0
				|| !FMath::IsFinite(Segment.StartPos) || Segment.StartPos < 0.f
				|| !FMath::IsFinite(Segment.AnimStartTime) || !FMath::IsFinite(Segment.AnimEndTime)
				|| Segment.AnimStartTime < 0.f || Segment.AnimEndTime <= Segment.AnimStartTime
				|| Segment.AnimEndTime > Sequence->GetPlayLength() + UE_KINDA_SMALL_NUMBER || !FMath::IsFinite(Segment.GetEndPos()))
			{
				Error = FString::Printf(TEXT("Invalid trim, loop count or rate in slot '%s'."), *Track.SlotName.ToString());
				return false;
			}
			if (!bSelected || Segment.StartPos >= Bound.EndSeconds || Segment.GetEndPos() <= Bound.StartSeconds) { continue; }
			bIntersects = true;
			if (Sequence->IsValidAdditive() != Bound.Layer.bAdditive
				|| (Sequence->GetAdditiveAnimType() != AAT_None) != Bound.Layer.bAdditive)
			{
				Error = FString::Printf(TEXT("Additive setting does not match '%s'."), *Sequence->GetName());
				return false;
			}
			if (!ReadMarkers(Segment, *Sequence, Bound, Error)) { return false; }
		}
		if (bSelected && !bIntersects)
		{
			Error = TEXT("The requested slot has no animation in the selected section.");
			return false;
		}
		return true;
	}
}

bool FDreamSkillMontageBuilder::Build(const FDreamSkillAnimLayer& Layer, UAnimationAsset* Source, USkeleton* Skeleton,
	FDreamSkillBoundLayer& Out, FString& Error)
{
	using namespace UE::DreamSkill::MontageBuilder;
	Error.Reset();
	if (!IsInGameThread() || !IsValid(Source) || !IsValid(Skeleton) || Source->GetSkeleton() != Skeleton)
	{
		Error = TEXT("Bind a loaded animation on the character's skeleton on the game thread.");
		return false;
	}
	if (Layer.Slot.IsNone() || !Skeleton->ContainsSlotName(Layer.Slot))
	{
		Error = FString::Printf(TEXT("Unknown skeleton slot '%s'."), *Layer.Slot.ToString());
		return false;
	}
	const FName Group = Skeleton->GetSlotGroupName(Layer.Slot);
	if (Group.IsNone() || (!Layer.Group.IsNone() && Group != Layer.Group))
	{
		Error = FString::Printf(TEXT("Slot '%s' belongs to group '%s', expected '%s'."),
			*Layer.Slot.ToString(), *Group.ToString(), *Layer.Group.ToString());
		return false;
	}

	UAnimMontage* Montage = Cast<UAnimMontage>(Source);
	if (!Montage)
	{
		auto* Sequence = Cast<UAnimSequence>(Source);
		if (!Sequence || !Layer.Section.IsNone() || !Sequence->CanBeUsedInComposition()
			|| !FMath::IsFinite(Sequence->RateScale) || FMath::IsNearlyZero(Sequence->RateScale)
			|| !FMath::IsFinite(Sequence->GetPlayLength()) || Sequence->GetPlayLength() <= 0.f)
		{
			Error = TEXT("Expected a playable sequence without a section, or an authored montage.");
			return false;
		}
		// Let the movement/animation owner control the loop. Do not begin fading before
		// the logical end of a short clip, even when its duration is less than the blend.
		Montage = UAnimMontage::CreateSlotAnimationAsDynamicMontage(Sequence, Layer.Slot, 0.08f, 0.08f, 1.f, 1, 0.f);
		if (!Montage)
		{
			Error = TEXT("Could not create a transient sequence montage.");
			return false;
		}
		Montage->SetFlags(RF_Transient);
	}

	FDreamSkillBoundLayer Bound;
	Bound.Layer = Layer;
	Bound.Layer.Group = Group;
	Bound.Montage.Reset(Montage);
	if (!SectionRange(*Montage, Bound, Error)) { return false; }
	TSet<FName> Slots;
	for (const FSlotAnimationTrack& Track : Montage->SlotAnimTracks)
	{
		if (Slots.Contains(Track.SlotName) || !Skeleton->ContainsSlotName(Track.SlotName)
			|| Skeleton->GetSlotGroupName(Track.SlotName) != Group)
		{
			Error = FString::Printf(TEXT("Duplicate, missing or incompatible montage slot '%s'."), *Track.SlotName.ToString());
			return false;
		}
		Slots.Add(Track.SlotName);
		if (!ValidateTrack(Track, *Skeleton, Bound, Error)) { return false; }
	}
	if (!Slots.Contains(Layer.Slot))
	{
		Error = FString::Printf(TEXT("The montage does not play slot '%s'."), *Layer.Slot.ToString());
		return false;
	}
	if (Layer.Sync != EDreamSkillSync::Master && (Montage->HasRootMotion()
		|| Montage->bEnableRootMotionTranslation || Montage->bEnableRootMotionRotation))
	{
		Error = TEXT("Only the master animation may supply root motion.");
		return false;
	}
	Out = MoveTemp(Bound);
	return true;
}
