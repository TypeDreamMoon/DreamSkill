// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillSpace.generated.h"

struct FDreamSkillAction;

UENUM(BlueprintType)
enum class EDreamSkillSpaceMode : uint8
{
	Isolated,
	Hybrid
};

UENUM(BlueprintType)
enum class EDreamSkillSpaceFallback : uint8
{
	World,
	Short
};

/** A viewer-local scene request. The project resolves Scene against its own approved bindings. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillSpaceSpec
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bEnabled = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillSpaceMode Mode = EDreamSkillSpaceMode::Hybrid;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillSpaceFallback Fallback = EDreamSkillSpaceFallback::World;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Scene;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Role;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "ms"))
	int32 EnterMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "ms"))
	int32 ReturnMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FIntPoint Size = FIntPoint(960, 540);

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FIntPoint BudgetSize = FIntPoint(480, 270);

	bool Validate(const FDreamSkillAction& Action, FString& Error, FName* OutField = nullptr) const;
};
