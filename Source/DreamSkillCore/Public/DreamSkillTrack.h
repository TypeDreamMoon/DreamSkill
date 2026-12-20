// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillTrack.generated.h"

UENUM(BlueprintType)
enum class EDreamSkillTrackFieldType : uint8
{
	Number, Integer, Bool, Name, Text, Centimeters, Seconds
};

/** Canonical values. Time fields are stored in seconds and distances in centimetres. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillTrackValue
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	EDreamSkillTrackFieldType Type = EDreamSkillTrackFieldType::Number;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	double Number = 0.;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	bool bBool = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	FString Text;
	FString ToSource() const;
};

/** Closed-open interval on the action clock. Only values and identifiers cross a cook. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillTrack
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Id;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Type;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	int32 Version = 1;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	int32 StartMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	int32 EndMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bOptional = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FDreamSkillTrackValue> Params;
	bool Validate(int32 DurationMs, FString& Error) const;
};

USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillTrackField
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	FName Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	EDreamSkillTrackFieldType Type = EDreamSkillTrackFieldType::Number;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	bool bRequired = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	FString DefaultValue;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	bool bRanged = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	double Min = 0.;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	double Max = 0.;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	FString Label;
	bool Parse(const FString& Source, FDreamSkillTrackValue& Out, FString& Error) const;
	bool Accepts(const FDreamSkillTrackValue& Value) const;
};

USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillTrackSchema
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	FName Type;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	int32 Version = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	FString Label;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	bool bOptional = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	TArray<FDreamSkillTrackField> Fields;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DreamSkill")
	bool bPreview = false;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bBlueprint = false;

	bool Validate(FString& Error) const;
	bool Compile(FDreamSkillTrack& Track, const TMap<FName, FString>& Raw, FString& Error, FName& InvalidField) const;
	bool Matches(const FDreamSkillTrack& Track) const;
};
