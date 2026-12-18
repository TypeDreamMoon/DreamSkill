// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "DreamSkillExecution.h"
#include "DreamSkillPairParticipant.generated.h"

class UAnimSequenceBase;
class UDreamSkillComponent;
struct FDreamSkillInteraction;

/** A clip can be a baked sequence or a montage. Optional source times are Align, Contact, Commit, Release in ms. */
USTRUCT(BlueprintType)
struct DREAMSKILLRUNTIME_API FDreamSkillPairClip
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="DreamSkill")
	TObjectPtr<UAnimSequenceBase> Animation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="DreamSkill")
	FName Slot = TEXT("DefaultSlot");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="DreamSkill")
	TArray<int32> SyncMs;
};

/** An immutable sample. Only the initiator's authoritative host can advance the session. */
struct DREAMSKILLRUNTIME_API FDreamSkillPairFrame
{
	FDreamSkillActionHandle Handle;
	TWeakObjectPtr<AActor> Initiator, Receiver;
	FName Variant, Effect, Marker, Outcome;
	FName InitiatorPose, ReceiverPose;
	int32 TimeMs = 0, InitiatorMs = 0, ReceiverMs = 0;
	bool bCommitted = false;
};

struct DREAMSKILLRUNTIME_API FDreamSkillPairRule
{
	/** Pure. Checked during preparation, adoption and immediately before the commit marker. */
	TFunction<bool(const FDreamSkillPairFrame&)> Eligible;
	/** Authority-only. Return the project outcome. None signals a fault and never retries. */
	TFunction<FName(const FDreamSkillPairFrame&)> Apply;
};

/** One participant per actor. The receiver registers the outcomes it accepts. */
UCLASS(ClassGroup=(DreamSkill), meta=(BlueprintSpawnableComponent))
class DREAMSKILLRUNTIME_API UDreamSkillPairParticipant : public UActorComponent
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category="DreamSkill")
	TMap<FName, FDreamSkillPairClip> Clips;

	/** Permit server-only and procedural playback when disabled. A configured broken clip always rejects. */
	UPROPERTY(EditAnywhere, Category="DreamSkill")
	bool bRequireAnimation = false;

	/** Optional in-world camera for the local initiator, keyed by effect. Leave unset when a director owns the view. */
	UPROPERTY(EditInstanceOnly, Category="DreamSkill")
	TMap<FName, TObjectPtr<AActor>> LocalShots;

	TMap<FName, FDreamSkillPairRule> Effects;
	/** Optional per-actor consent and state policy. No world changes here. */
	TFunction<bool(const FDreamSkillPairFrame&)> CanJoin;
	DECLARE_MULTICAST_DELEGATE_OneParam(FSample, const FDreamSkillPairFrame&);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FControl, const FDreamSkillPairFrame&, bool);
	/** Use this to extend the default movement lock with project AI, camera or input state. */
	FControl OnControl;
	FSample OnSample;
	bool IsPaired() const { return Ticket.ExecutionId.IsValid(); }
	FDreamSkillActionHandle TicketForPair() const { return Ticket; }
	/** Ordinary interruptions obey the pair's commit policy. A disconnect always releases both actors. */
	bool Interrupt(const FDreamSkillActionHandle& Expected);
	bool Disconnect(const FDreamSkillActionHandle& Expected);
protected:
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend struct FDreamSkillInteraction;
	TWeakObjectPtr<UDreamSkillComponent> Host;
	FDreamSkillActionHandle Ticket;
};
