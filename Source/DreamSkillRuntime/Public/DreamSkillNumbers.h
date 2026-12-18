// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillBackend.h"
#include "DreamSkillExpression.h"
#include "DreamSkillNumbers.generated.h"

class UCurveFloat;
class UDataTable;

/** Explicit per-character bindings. Tables use one numeric row name per level. */
UCLASS(BlueprintType)
class DREAMSKILLRUNTIME_API UDreamSkillNumbers : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="DreamSkill", meta=(ClampMin="1"))
	int32 Level = 1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="DreamSkill")
	TMap<FName, TObjectPtr<UDataTable>> Tables;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="DreamSkill")
	TMap<FName, TObjectPtr<UCurveFloat>> Curves;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="DreamSkill")
	TMap<FName, FDreamSkillValue> Variables;
	/** Bind an explicit extension catalog for the desired execution domain. */
	decltype(FDreamSkillExpressionContext::Call) Call;

	bool ReadCell(FName Asset, double Row, FName Column, double& Out, FString& Error) const;
	bool SampleCurve(FName Asset, double Input, double& Out, FString& Error) const;
};

/** Short-lived, game-thread evaluation frame. Only the numeric snapshot and final powers escape. */
class DREAMSKILLRUNTIME_API FDreamSkillCalculation : FNoncopyable
{
public:
	FDreamSkillCalculation(const FDreamSkillRequest& In, const UDreamSkillNumbers* Bindings,
		const TMap<FName, float>& Captured, int64 ExecutionMs, double Fps = 60.0);
	bool Evaluate(const FString& Text, FDreamSkillValue& Out, FString& Error);
	bool CaptureAction(TMap<FName, float>& Out, FString& Error);
	bool Power(const FString& Text, float& Out, FString& Error);
private:
	const FDreamSkillRequest& Request;
	const UDreamSkillNumbers* Numbers;
	TMap<FName, float> Attributes;
	FDreamSkillExpressionContext Context;
	TMap<FName, FDreamSkillValue> Cache;
	TSet<FName> Visiting;
	double Elapsed;
	bool Resolve(FName Key, FDreamSkillValue& Out, FString& Error);
};
