// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillBackend.h"
#include "DreamSkillGASCosts.h"
#include "DreamSkillGameplayAbility.h"
#include "DreamSkillGASBackend.generated.h"

/** Synchronous authority backend. The host decides when a committed replacement
 * takes over and then stops the previous execution by its exact handle. */
UCLASS()
class DREAMSKILLGAS_API UDreamSkillGASBackend : public UDreamSkillBackend
{
	GENERATED_BODY()

public:
	FDreamSkillGASCosts Costs;

	/** Project-specific ability symbols. Unmapped custom symbols reject equipment. */
	UPROPERTY()
	TMap<FName, TSubclassOf<UDreamSkillGameplayAbility>> Abilities;

	virtual FName Kind() const override { return TEXT("GAS"); }
	virtual bool Equip(AActor* Owner, const UDreamSkillSet& Set, FString& Error) override;
	virtual void Reset() override;
	virtual FName Query(const FDreamSkillRequest& In) const override;
	virtual FDreamSkillReply Request(const FDreamSkillRequest& In) override;
	virtual bool IsLive(const FDreamSkillActionHandle& Handle) const override;
	virtual void Stop(const FDreamSkillActionHandle& Handle, bool bCancelled) override;
	virtual void Abort(const FGuid& RequestId) override;
	virtual bool HasTag(FName Tag) const override;
#if WITH_EDITOR
	virtual void DebugValues(TMap<FName, float>& Resources, TArray<FName>& Tags) const override;
#endif

	FGameplayAbilitySpecHandle FindSpec(FName Slot) const;

private:
	friend class UDreamSkillGameplayAbility;
	struct FGrant
	{
		FGameplayAbilitySpecHandle Spec;
		FName Skill;
		FName Ability;
	};
	struct FAttempt;
	FAttempt* Attempt = nullptr;
	TWeakObjectPtr<UAbilitySystemComponent> ASC;
	TWeakObjectPtr<AActor> Avatar;
	TMap<FName, FGrant> Grants;
	TMap<FGameplayAbilitySpecHandle, FDreamSkillActionHandle> Running;
	uint64 LastSubmitted = 0;
	FDelegateHandle EndedDelegate;
	bool bBusy = false;
	bool bResetQueued = false;
	mutable FGameplayAbilitySpecHandle Checking;

	void LeaveOperation();
	FName CheckRequest(const FDreamSkillRequest& In) const;
	FDreamSkillReply Rejected(FName Reason) const;
	bool Authorize(FGameplayAbilitySpecHandle Spec);
	bool Commit(FGameplayAbilitySpecHandle Spec);
	bool IsInstant(FGameplayAbilitySpecHandle Spec) const;
	void Ended(const FAbilityEndedData& Data);
};
