// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillTrack.h"
#include "DreamSkillTrackRegistry.generated.h"

USTRUCT(BlueprintType)
struct DREAMSKILLRUNTIME_API FDreamSkillTrackContext
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TObjectPtr<AActor> Owner = nullptr;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FGuid ExecutionId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	int32 Generation = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Slot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Action;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FDreamSkillTrack Track;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	int32 TimeMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bCancelled = false;
};

struct DREAMSKILLRUNTIME_API FDreamSkillTrackCallbacks
{
	TFunction<void(const FDreamSkillTrackContext&)> OnBegin;
	TFunction<void(const FDreamSkillTrackContext&)> OnSample;
	TFunction<void(const FDreamSkillTrackContext&)> OnEnd;
	TFunction<FString(const FDreamSkillTrack&, int32)> OnPreview;
	TFunction<bool()> IsAvailable;
};

/** Game thread only. Register at startup and unregister before releasing provider code. */
struct DREAMSKILLRUNTIME_API FDreamSkillTrackRegistry
{
	static FGuid Register(const FDreamSkillTrackSchema& Schema, FDreamSkillTrackCallbacks Callbacks, FString& Error);
	static bool Unregister(FGuid Token);
	static bool Find(FName Type, int32 Version, FDreamSkillTrackSchema& Out);
	static TArray<FDreamSkillTrackSchema> List();
	static uint64 Revision();
	static bool Preview(const FDreamSkillTrack& Track, int32 TimeMs, FString& Result);
};
