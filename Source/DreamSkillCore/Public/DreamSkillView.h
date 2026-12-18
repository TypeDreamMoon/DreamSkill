// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillView.generated.h"

UENUM(BlueprintType)
enum class EDreamSkillViewMode : uint8
{
	World,
	Override
};

/** A viewer-local presentation request. All times belong to the authoritative action clock. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillViewSpec
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bEnabled = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillViewMode Mode = EDreamSkillViewMode::World;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "ms"))
	int32 EnterMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "ms"))
	int32 ReturnMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "ms"))
	int32 RecoverMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "ms"))
	int32 FadeMs = 0;

	/** Local exposure compensation in EV. Never changes the world's lighting. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	float Exposure = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bHideHUD = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bBlockMove = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bBlockLook = false;

	bool Validate(int32 DurationMs, FString& Error, FName* OutField = nullptr) const;
};
