// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "DreamSkillDefinition.generated.h"

/** Compiled action-local interval [StartMs, EndMs). Window names are scoped to the action. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillWindow
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Id;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "0", Units = "ms"))
	int32 StartMs = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "1", Units = "ms"))
	int32 EndMs = 0;

	/** Optional track classification, e.g. combo or cancel. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Kind;

	bool Contains(int32 TimeMs) const { return TimeMs >= StartMs && TimeMs < EndMs; }
};

UENUM(BlueprintType)
enum class EDreamSkillPriority : uint8
{
	Low,
	Normal,
	Medium,
	High,
	Critical
};

/** The enclosing slot and action, followed by Id, identify this edge across revisions. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillTransition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Id;

	/** Local action, Slot.Action or End. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Target;

	/** Named event, such as Input.Light, Input.Bow.Released or Completed. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Trigger;

	/** Optional window on the source action. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Window;

	/** Optional destination when the request is rejected. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Fallback;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillPriority Priority = EDreamSkillPriority::Normal;
};

USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillAction
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Id;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "0", Units = "ms"))
	int32 DurationMs = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bInstant = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillWindow> Windows;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillTransition> Transitions;

	/** Additional resource cost on entry. Whole-skill costs are separate. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, float> Cost;

	const FDreamSkillWindow* FindWindow(FName WindowId) const;
};

/** Shareable value snapshot. A reference consists of SkillId, Version and a scoped authored name. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillDefinition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName SkillId;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Entry;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "1"))
	int32 Version = 1;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FText DisplayName;

	/** Symbol resolved by the selected backend. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Ability;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bPassive = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FGameplayTagContainer Tags;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FGameplayTagContainer BlockedTags;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, float> Cost;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "0", Units = "ms"))
	int32 CooldownMs = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillAction> Actions;

	const FDreamSkillAction* FindAction(FName ActionId) const;

	/** Check local references. Qualified destinations require the owning skill set. */
	bool Validate(FString& Error) const;
};

UCLASS(BlueprintType)
class DREAMSKILLCORE_API UDreamSkillAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FDreamSkillDefinition Definition;
};

/** Named equipment slots can share one skill. Mutable execution state belongs to the user of this set. */
UCLASS(BlueprintType)
class DREAMSKILLCORE_API UDreamSkillSet : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName SetId;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "1"))
	int32 Version = 1;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Character;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Backend;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Tree;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "1"))
	int32 FrameRate = 60;

	/** Zero limits commands to the current scheduling round. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "0", Units = "ms"))
	int32 InputBufferMs = 180;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, TObjectPtr<UDreamSkillAsset>> Skills;

	/** Input resource to command name. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FName> Inputs;

	/** Logical playback channel to animation slot. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FName> Channels;

	const FDreamSkillDefinition* FindSkill(FName Slot) const;
	bool Validate(FString& Error) const;
};
