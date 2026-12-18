// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillCameraRig.generated.h"

UENUM(BlueprintType)
enum class EDreamSkillCameraEase : uint8
{
	Linear,
	Smooth,
	Step,
	Rail
};

/** Anchor-local camera pose and lens settings at an absolute action time. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillCameraKey
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Id;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "ms"))
	int32 TimeMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "cm"))
	FVector Position = FVector::ZeroVector;

	/** Relative adjustment when tracking a role, absolute local rotation otherwise. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FRotator Rotation = FRotator::ZeroRotator;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	float FOV = 50.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "cm"))
	float FocusCm = 500.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	float Aperture = 4.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	float OrbitDeg = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "cm"))
	float ShakeCm = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	float FrequencyHz = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillCameraEase Ease = EDreamSkillCameraEase::Linear;

	bool Validate(int32 DurationMs, FString& Error, FName* OutField = nullptr) const;
};

USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillCameraRig
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bEnabled = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Anchor = TEXT("Self");

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName LookAt;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "cm"))
	FVector Pivot = FVector::ZeroVector;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillCameraKey> Keys;

	bool Validate(int32 DurationMs, FString& Error) const;
};
