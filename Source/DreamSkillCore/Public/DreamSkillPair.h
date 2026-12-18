// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillPair.generated.h"

struct FDreamSkillAction;

/** Two action-local participants. The action owns the clock and all four synchronization markers. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillPairSpec
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bEnabled = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Initiator;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Receiver;

	/** Project-defined result requested at Commit. The pose does not determine the outcome. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Effect;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName InitiatorPose;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName ReceiverPose;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName FromBone;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName ToBone;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "cm"))
	float DistanceCm = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "cm"))
	float MaxDistanceCm = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "cm"))
	float MaxHeightCm = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "cm"))
	float TravelCm = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bInterruptAfterCommit = false;

	/** OutField identifies the offending declaration for source diagnostics. */
	bool Validate(const FDreamSkillAction& Action, FString& Error, FName* OutField = nullptr) const;
};
