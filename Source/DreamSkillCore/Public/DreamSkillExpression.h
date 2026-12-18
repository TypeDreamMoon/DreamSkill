// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillExpression.generated.h"

UENUM(BlueprintType)
enum class EDreamSkillUnit : uint8
{
	Scalar, Time, Distance, Speed, Bool, Name
};

/** Canonical units are seconds, centimeters and centimeters per second. Bool is exactly 0 or 1. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillValue
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	double Number = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	EDreamSkillUnit Unit = EDreamSkillUnit::Scalar;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	FName Name = NAME_None;
};

/** Callbacks are pure lookups. Return false with a reason when a binding or row is unavailable. */
struct DREAMSKILLCORE_API FDreamSkillExpressionContext
{
	TFunction<bool(FName, FDreamSkillValue&, FString&)> Resolve;
	/** Table(asset, scalar row, column) and Curve(asset, scalar input) return scalar values. */
	TFunction<bool(FName, double, FName, double&, FString&)> Table;
	TFunction<bool(FName, double, double&, FString&)> Curve;
	/** Project functions receive evaluated arguments. Resolve supplies named values such as Self and State.Dead. */
	TFunction<bool(FName, TConstArrayView<FDreamSkillValue>, FDreamSkillValue&, FString&)> Call;

	/** Optional context for authored frame and percent time literals. */
	double FrameRate = 0;
	double DurationSeconds = 0;
};

struct DREAMSKILLCORE_API FDreamSkillExpression
{
	/** Evaluate one expression. On failure Out is unchanged and Error includes a one-based character position. */
	static bool Evaluate(const FString& Source, const FDreamSkillExpressionContext& Context, FDreamSkillValue& Out, FString& Error);
};
