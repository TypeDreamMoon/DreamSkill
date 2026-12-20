// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillTrackRegistry.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Templates/SubclassOf.h"
#include "DreamSkillBlueprintTrack.generated.h"

/**
 * One shared runtime instance per registration. Keep per-action state keyed by
 * ExecutionId, Generation and Track.Id. Release any actor references at End.
 * Events are synchronous. Do not defer cleanup to timers or latent actions.
 */
UCLASS(Abstract, Blueprintable, BlueprintType)
class DREAMSKILLRUNTIME_API UDreamSkillBlueprintTrack : public UObject
{
	GENERATED_BODY()

public:
	/** Required. Called once when the action enters the interval. */
	UFUNCTION(BlueprintImplementableEvent, Category = "DreamSkill|Tracks")
	void OnTrackBegin(const FDreamSkillTrackContext& Context);

	UFUNCTION(BlueprintImplementableEvent, Category = "DreamSkill|Tracks")
	void OnTrackSample(const FDreamSkillTrackContext& Context);

	/** Release effects on both natural completion and cancellation. */
	UFUNCTION(BlueprintImplementableEvent, Category = "DreamSkill|Tracks")
	void OnTrackEnd(const FDreamSkillTrackContext& Context);

	/** Required for preview-enabled schemas. Runs on a separate instance, without an actor. */
	UFUNCTION(BlueprintImplementableEvent, Category = "DreamSkill|Tracks")
	FString OnTrackPreview(const FDreamSkillTrack& Track, int32 TimeMs) const;
};

UCLASS()
class DREAMSKILLRUNTIME_API UDreamSkillBlueprintTrackLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Returns an invalid token on failure. The registry owns the transient provider until Unregister Track. */
	UFUNCTION(BlueprintCallable, Category = "DreamSkill|Tracks")
	static FGuid RegisterTrack(TSubclassOf<UDreamSkillBlueprintTrack> ProviderClass,
		const FDreamSkillTrackSchema& Schema, UDreamSkillBlueprintTrack*& Provider, FString& Error);

	/** Call before world teardown or provider recompilation. Only the registering token can remove an entry. */
	UFUNCTION(BlueprintCallable, Category = "DreamSkill|Tracks")
	static bool UnregisterTrack(FGuid Token);

	/** Read the canonical typed value. A missing parameter returns false and resets Value. */
	UFUNCTION(BlueprintPure, Category = "DreamSkill|Tracks")
	static bool ReadTrackParameter(const FDreamSkillTrack& Track, FName Name, FDreamSkillTrackValue& Value);
};
