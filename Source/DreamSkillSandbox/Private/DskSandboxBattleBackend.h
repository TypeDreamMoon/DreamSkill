// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillBackend.h"
#include "DskSandboxBattleBackend.generated.h"

/** Authority and payment for the isolated preview. Hits and movement belong to the combat driver. */
UCLASS(Transient)
class UDskSandboxBattleBackend final : public UDreamSkillBackend
{
	GENERATED_BODY()

public:
	virtual FName Kind() const override { return TEXT("Sandbox"); }
	virtual bool Equip(AActor* Owner, const UDreamSkillSet& Set, FString& Error) override;
	virtual void Reset() override;
	virtual FName Query(const FDreamSkillRequest& In) const override;
	virtual FDreamSkillReply Request(const FDreamSkillRequest& In) override;
	virtual bool IsLive(const FDreamSkillActionHandle& Handle) const override;
	virtual void Stop(const FDreamSkillActionHandle& Handle, bool bCancelled) override;

	int32 NowMs = 0;
private:
	FName Check(const FDreamSkillRequest& In, TMap<FName, float>& Prices) const;
	TWeakObjectPtr<AActor> Authority;
	TWeakObjectPtr<const UDreamSkillSet> Equipped;
	FDreamSkillActionHandle Running;
	TMap<FName, float> Balances;
	TMap<FName, int64> ReadyAt;
	uint64 LastSequence = 0;
};
