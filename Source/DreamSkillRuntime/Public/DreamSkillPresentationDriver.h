// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "DreamSkillBackend.h"
#include "DreamSkillPresentationDriver.generated.h"

/** A notification, never a gameplay request. Same key and generation mean the same confirmed event. */
struct DREAMSKILLRUNTIME_API FDreamSkillNotice
{
	FDreamSkillActionHandle Handle;
	FGuid Id;
	TOptional<FVector> HitPoint;
	TArray<FString> Calls;
};

/** An optional observer. Presentation cannot accept or reject a gameplay transaction. */
UCLASS(Abstract)
class DREAMSKILLRUNTIME_API UDreamSkillPresentationDriver : public UActorComponent
{
	GENERATED_BODY()
public:
	virtual void OnRevision(const UDreamSkillSet& Set) {}
	virtual void BeginAction(const FDreamSkillRequest& Request) {}
	virtual void Sample(const FDreamSkillActionHandle& Handle, int32 LocalMs) {}
	virtual void Notify(const FDreamSkillNotice& Notice) {}
	/** Instant abilities can coexist with a foreground cast. Never replace its director. */
	virtual void NotifyInstant(const FDreamSkillNotice& Notice) {}
	virtual void EndAction(const FDreamSkillActionHandle& Handle, bool bCompleted) {}
	virtual void Interrupt() {}
	virtual void Detach() {}
};
