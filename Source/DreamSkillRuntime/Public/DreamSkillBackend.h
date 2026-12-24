// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillExecution.h"
#include "DreamSkillRoles.h"
#include "DreamSkillBackend.generated.h"

enum class EDreamSkillResult : uint8
{
	CommittedRunning, CommittedFinished, RejectedAlive, RejectedStopped, Pending, Faulted
};

struct DREAMSKILLRUNTIME_API FDreamSkillContext
{
	// Supplied by authoritative gameplay code, never directly from client payloads.
	FName TargetKind;
	double DistanceCm = -1;
	double HP = -1, MaxHP = -1;
	FName Event;
	FGuid EventId;
	bool bSelfTarget = false;
	double FinalDamage = 0;
	TSet<FName> Tags;
	TFunction<bool(const FString&)> Evaluate;
};

struct DREAMSKILLRUNTIME_API FDreamSkillRequest
{
	FGuid RequestId;
	/** Increasing per backend. Unlike RequestId this also orders rejected or delayed submissions. */
	uint64 Sequence = 0;
	int32 FrameRate = 60;
	FName Slot;
	FDreamSkillActionHandle Handle;
	TSharedPtr<const FDreamSkillDefinition> Definition;
	bool bInternal = false;
	FDreamSkillContext Context;
	/** A retained request cannot prolong a snapshot, a temporary object or a lease. */
	TWeakPtr<const FDreamSkillRoleBindings> Roles;
	bool ReadRole(FName Name, TArray<FDreamSkillRoleValue>& Out) const
	{
		Out.Reset();
		const auto View = Roles.Pin();
		return View && View->Read(Handle, Name, Out);
	}
	const FDreamSkillAction* Action() const { return Definition ? Definition->FindAction(Handle.ActionId) : nullptr; }
};

struct DREAMSKILLRUNTIME_API FDreamSkillReply
{
	EDreamSkillResult Result = EDreamSkillResult::RejectedStopped;
	FName Reason;
	bool Committed() const { return Result == EDreamSkillResult::CommittedRunning || Result == EDreamSkillResult::CommittedFinished; }
};

/** Owned by exactly one component. All operations and notifications run on the game thread. */
UCLASS(Abstract)
class DREAMSKILLRUNTIME_API UDreamSkillBackend : public UObject
{
	GENERATED_BODY()

public:
	virtual FName Kind() const { return NAME_None; }
	virtual bool Equip(AActor* Owner, const UDreamSkillSet& Set, FString& Error) { return false; }
	virtual void Reset() {}
	/** NAME_None means eligible. No cost or cooldown may be applied here. */
	virtual FName Query(const FDreamSkillRequest& Request) const { return TEXT("Unavailable"); }
	virtual FDreamSkillReply Request(const FDreamSkillRequest& In) { return {}; }
	virtual bool IsLive(const FDreamSkillActionHandle& Handle) const { return false; }
	virtual void Stop(const FDreamSkillActionHandle& Handle, bool bCancelled) {}
	virtual void Abort(const FGuid& RequestId) {}
	virtual bool HasTag(FName Tag) const { return false; }
#if WITH_EDITOR
	/** Optional, read-only data for an attached local inspector. No ASC dependency in the runtime. */
	virtual void DebugValues(TMap<FName, float>& Resources, TArray<FName>& Tags) const {}
#endif

	DECLARE_DELEGATE_TwoParams(FEnded, FDreamSkillActionHandle, bool);
	FEnded OnEnded;
	DECLARE_DELEGATE_ThreeParams(FResolved, FGuid, FDreamSkillActionHandle, FDreamSkillReply);
	FResolved OnResolved;

private:
	friend class UDreamSkillComponent;
	uint64 NextSequence = 1;
};
