// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillEffects.generated.h"

struct FDreamSkillAction;

UENUM(BlueprintType)
enum class EDreamSkillEffectKind : uint8
{
	Niagara,
	Material,
	Light,
	Screen,
	Sound,
	Music
};

UENUM(BlueprintType)
enum class EDreamSkillEffectLayer : uint8
{
	Battlefield,
	Realm,
	Both
};

/** A viewer-local effect sampled on the action clock. Asset names are project binding keys. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillEffect
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Id;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillEffectKind Kind = EDreamSkillEffectKind::Niagara;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillEffectLayer Layer = EDreamSkillEffectLayer::Both;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Asset;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Role = TEXT("Self");

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Socket;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Parameter;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "ms"))
	int32 StartMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "ms"))
	int32 EndMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "ms"))
	int32 FadeInMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "ms"))
	int32 FadeOutMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	float Strength = 1.f;

	/** Centimeters for scene effects, normalized radius for screen effects. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	float Radius = 500.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	float Rate = 1.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FLinearColor Color = FLinearColor::White;

	/** Centimeters for scene effects, UV offset from center for screen effects. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FVector Offset = FVector::ZeroVector;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bBudget = true;

	/** Linear envelope on [StartMs, EndMs), before applying Strength. */
	float Weight(int32 TimeMs) const;
	bool Validate(const FDreamSkillAction& Action, FString& Error, FName* OutField = nullptr) const;
};
