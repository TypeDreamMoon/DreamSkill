// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillBackend.h"
#include "DreamSkillMinimalBackend.generated.h"

/**
 * Synchronous, authority-only backend for direct component requests. No ability system required.
 * Configure effects and resources, assign Host->Execute = Backend->MakeExecutor(), then equip.
 * The project advances NowMs on its authoritative clock, independently of action-local samples.
 */
UCLASS(Transient)
class DREAMSKILLRUNTIME_API UDreamSkillMinimalBackend final : public UDreamSkillBackend
{
	GENERATED_BODY()

public:
	using FEffect = TFunction<bool(const FDreamSkillRequest&)>;
	using FExecutor = TFunction<bool(const FDreamSkillRequest&, const TArray<FString>&)>;

	/** Exact compiled Execute calls. Unregistered calls reject before payment. False after commit is a fault. */
	TMap<FString, FEffect> Effects;
	/** Optional side-effect-free policy, checked on query and again at commit. */
	TFunction<FName(const FDreamSkillRequest&)> CanCommit;
	/** Project-supplied balances survive unequip. Costs and effects are not refunded on interruption. */
	TMap<FName, float> Resources;
	int64 NowMs = 0;
	FExecutor MakeExecutor();

	virtual FName Kind() const override { return TEXT("Minimal"); }
#if WITH_EDITOR
	virtual void DebugValues(TMap<FName, float>& Out, TArray<FName>& Tags) const override { Out = Resources; }
#endif
	virtual bool Equip(AActor* Owner, const UDreamSkillSet& Set, FString& Error) override;
	virtual void Reset() override;
	virtual FName Query(const FDreamSkillRequest& In) const override;
	virtual FDreamSkillReply Request(const FDreamSkillRequest& In) override;
	virtual bool IsLive(const FDreamSkillActionHandle& Handle) const override;
	virtual void Stop(const FDreamSkillActionHandle& Handle, bool bCancelled) override;

private:
	struct FDispatch
	{
		FGuid RequestId;
		FDreamSkillActionHandle Handle;
		TArray<FString> Calls;
		TArray<FEffect> Operations;
	};

	FName Check(const FDreamSkillRequest& In, TMap<FName, float>& Prices, FDispatch* Dispatch) const;
	bool ExecuteOnce(const FDreamSkillRequest& In, const TArray<FString>& Calls);

	TWeakObjectPtr<AActor> Authority;
	TMap<FName, FName> Slots;
	TMap<FName, int64> Expiry;
	TMap<FName, FDreamSkillActionHandle> Running;
	FDispatch Pending;
	uint64 LastSubmitted = 0;
	int64 LastCommitMs = 0;
	mutable bool bBusy = false;
};
