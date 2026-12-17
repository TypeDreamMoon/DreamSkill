// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillExecution.h"

bool FDreamSkillPublication::Publish(const FDreamSkillDefinition& Candidate, FString& Error)
{
	Error.Reset();
	if (Latest && Candidate.SkillId != Latest->SkillId)
	{
		Error = FString::Printf(TEXT("Cannot publish skill '%s' over '%s'."), *Candidate.SkillId.ToString(), *Latest->SkillId.ToString());
		return false;
	}
	if (Latest && Candidate.Version <= Latest->Version)
	{
		Error = FString::Printf(TEXT("Skill '%s' version %d must be newer than %d."),
			*Candidate.SkillId.ToString(), Candidate.Version, Latest->Version);
		return false;
	}
	if (!Candidate.Validate(Error))
	{
		return false;
	}

	Latest = MakeShared<FDreamSkillDefinition>(Candidate);
	return true;
}

bool FDreamSkillExecution::Begin(FGuid Owner, const FDreamSkillPublication& Publication, FName InitialAction)
{
	if (IsActive() || !Owner.IsValid())
	{
		return false;
	}
	TSharedPtr<const FDreamSkillDefinition> Definition = Publication.Acquire();
	const FDreamSkillAction* Entry = Definition ? Definition->FindAction(InitialAction.IsNone() ? Definition->Entry : InitialAction) : nullptr;
	if (!Entry)
	{
		return false;
	}

	Pinned = MoveTemp(Definition);
	Action = Entry;
	Handle = {Owner, FGuid::NewGuid(), Action->Id, 1, Pinned->Version};
	LocalTimeMs = 0;
	return true;
}

bool FDreamSkillExecution::EnterAction(const FDreamSkillActionHandle& Expected, FName ActionId)
{
	if (!IsCurrent(Expected) || Handle.Generation == MAX_uint32)
	{
		return false;
	}
	const FDreamSkillAction* Next = Pinned->FindAction(ActionId);
	if (!Next)
	{
		return false;
	}

	Action = Next;
	Handle.ActionId = Next->Id;
	++Handle.Generation;
	LocalTimeMs = 0;
	return true;
}

bool FDreamSkillExecution::AdvanceTo(const FDreamSkillActionHandle& Expected, int32 TimeMs)
{
	if (!IsCurrent(Expected) || TimeMs <= LocalTimeMs || TimeMs > Action->DurationMs)
	{
		return false;
	}
	LocalTimeMs = TimeMs;
	return true;
}

bool FDreamSkillExecution::IsWindowOpen(FName WindowId) const
{
	const FDreamSkillWindow* Window = Action ? Action->FindWindow(WindowId) : nullptr;
	return Window && Window->Contains(LocalTimeMs);
}

bool FDreamSkillExecution::Finish(const FDreamSkillActionHandle& Expected)
{
	if (!IsCurrent(Expected))
	{
		return false;
	}
	Action = nullptr;
	Pinned.Reset();
	Handle = {};
	LocalTimeMs = 0;
	return true;
}
