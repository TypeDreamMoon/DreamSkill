// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillDefinition.h"

/**
 * One skill's publication point. Serialize publication and acquisition on the owning thread.
 * Publishing copies the editable input, so existing casts never observe subsequent edits.
 */
class DREAMSKILLCORE_API FDreamSkillPublication
{
public:
	FDreamSkillPublication() = default;
	FDreamSkillPublication(const FDreamSkillPublication&) = delete;
	FDreamSkillPublication& operator=(const FDreamSkillPublication&) = delete;

	/** Only a valid, strictly newer version of the same skill may replace the current one. */
	bool Publish(const FDreamSkillDefinition& Candidate, FString& Error);
	TSharedPtr<const FDreamSkillDefinition> Acquire() const { return Latest; }

private:
	TSharedPtr<const FDreamSkillDefinition> Latest;
};

/** Capture by value when scheduling a callback. A re-entry gets a new generation even for the same action. */
struct DREAMSKILLCORE_API FDreamSkillActionHandle
{
	FGuid Owner;
	FGuid ExecutionId;
	FName ActionId;
	uint32 Generation = 0;
	int32 Version = 0;

	bool operator==(const FDreamSkillActionHandle&) const = default;
};

/**
 * State for one granted cast. The caller owns activation, transition policy, clocks and effects.
 * Every mutation after Begin must present the handle from the action that requested it.
 */
class DREAMSKILLCORE_API FDreamSkillExecution
{
public:
	FDreamSkillExecution() = default;
	FDreamSkillExecution(const FDreamSkillExecution&) = delete;
	FDreamSkillExecution& operator=(const FDreamSkillExecution&) = delete;

	bool Begin(FGuid Owner, const FDreamSkillPublication& Publication, FName InitialAction = NAME_None);
	bool EnterAction(const FDreamSkillActionHandle& Expected, FName ActionId);
	/** Absolute local milliseconds. Reject duplicate, backwards and out-of-range samples. */
	bool AdvanceTo(const FDreamSkillActionHandle& Expected, int32 TimeMs);
	bool Finish(const FDreamSkillActionHandle& Expected);

	bool IsActive() const { return Pinned.IsValid(); }
	bool IsCurrent(const FDreamSkillActionHandle& Expected) const { return IsActive() && Handle == Expected; }
	bool IsWindowOpen(FName WindowId) const;
	FDreamSkillActionHandle GetHandle() const { return Handle; }
	int32 GetLocalTimeMs() const { return LocalTimeMs; }
	TSharedPtr<const FDreamSkillDefinition> GetDefinition() const { return Pinned; }

private:
	TSharedPtr<const FDreamSkillDefinition> Pinned;
	/** A resolved pointer into the immutable version pinned above. */
	const FDreamSkillAction* Action = nullptr;
	FDreamSkillActionHandle Handle;
	int32 LocalTimeMs = 0;
};
