// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillBackend.h"
#include "DskHostTests.generated.h"

/** Deterministic backend. Tests choose the order in which outstanding and cancelled requests resolve. */
UCLASS(Transient)
class DREAMSKILLTESTS_API UDskAsyncTestBackend : public UDreamSkillBackend
{
	GENERATED_BODY()

public:
	virtual FName Kind() const override { return TEXT("AsyncTest"); }
	virtual bool Equip(AActor* Owner, const UDreamSkillSet& Set, FString& Error) override;
	virtual void Reset() override;
	virtual FName Query(const FDreamSkillRequest& In) const override { return Denial; }
	virtual FDreamSkillReply Request(const FDreamSkillRequest& In) override;
	virtual bool IsLive(const FDreamSkillActionHandle& Handle) const override { return Live.Contains(Handle); }
	virtual void Stop(const FDreamSkillActionHandle& Handle, bool bCancelled) override;
	virtual void Abort(const FGuid& RequestId) override { Aborts.Add(RequestId); }

	void Resolve(FDreamSkillRequest Ticket, EDreamSkillResult Result);
	void EndExternally(FDreamSkillActionHandle Handle, bool bCancelled);
	void Commit(const FDreamSkillRequest& Ticket);

	FName Denial;
	bool bPending = false;
	bool bEquipped = false;
	int32 RequestCount = 0;
	FDreamSkillRequest Last;
	TArray<FDreamSkillActionHandle> Live;
	TArray<FDreamSkillActionHandle> Stops;
	TArray<FGuid> Aborts;
};
