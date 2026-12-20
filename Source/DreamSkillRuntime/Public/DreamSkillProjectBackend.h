// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillBackend.h"
#include "DreamSkillProjectBackend.generated.h"

class UDreamSkillComponent;

/** Synchronous authority-side project integration. Hooks are per equipment and run on the game thread. */
struct DREAMSKILLRUNTIME_API FDreamSkillProjectHooks
{
	/** Required. Pure policy including affordability and cooldown. Called for previews and again before payment. */
	TFunction<FName(const FDreamSkillRequest&)> Validate;
	/**
	 * Required. Atomically charge and start cooldown. NAME_None means committed.
	 * Any denial must leave project state untouched. Apply skill cost/cooldown only on !bInternal,
	 * action costs on every entry. The host dispatches gameplay through its own Execute after payment.
	 */
	TFunction<FName(const FDreamSkillRequest&)> Commit;
	/** Required. Release this generation once. Normal handoffs and instant commits end with false. */
	TFunction<void(const FDreamSkillActionHandle&, bool bCancelled)> End;
	/** Optional tag lookup and final resource cleanup after all live actions have ended. */
	TFunction<bool(FName)> HasTag;
	TFunction<void()> Reset;
};

/** One-shot native adapter. Create a fresh instance per host and per equip. */
UCLASS(Transient)
class DREAMSKILLRUNTIME_API UDreamSkillProjectBackend final : public UDreamSkillBackend
{
	GENERATED_BODY()

public:
	static UDreamSkillProjectBackend* Create(UDreamSkillComponent& Host, FName Name, FDreamSkillProjectHooks Hooks);

	virtual FName Kind() const override { return BackendName; }
	virtual bool Equip(AActor* Owner, const UDreamSkillSet& Set, FString& Error) override;
	virtual void Reset() override;
	virtual FName Query(const FDreamSkillRequest& In) const override;
	virtual FDreamSkillReply Request(const FDreamSkillRequest& In) override;
	virtual bool IsLive(const FDreamSkillActionHandle& Handle) const override;
	virtual void Stop(const FDreamSkillActionHandle& Handle, bool bCancelled) override;
	virtual bool HasTag(FName Tag) const override;

private:
	FName Check(const FDreamSkillRequest& In) const;

	FName BackendName;
	FDreamSkillProjectHooks Policy;
	TWeakObjectPtr<AActor> Authority;
	TMap<FName, FName> Slots;
	TMap<FName, FDreamSkillActionHandle> Running;
	uint64 LastSubmitted = 0;
	mutable bool bBusy = false;
};
