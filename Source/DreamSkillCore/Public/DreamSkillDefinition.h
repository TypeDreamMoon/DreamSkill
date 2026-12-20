// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "DreamSkillRoles.h"
#include "DreamSkillPair.h"
#include "DreamSkillView.h"
#include "DreamSkillCameraRig.h"
#include "DreamSkillSpace.h"
#include "DreamSkillEffects.h"
#include "DreamSkillTrack.h"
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

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FString Guard;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FString SourceFile;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	int32 SourceLine = 0;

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

UENUM(BlueprintType)
enum class EDreamSkillHitShape : uint8
{
	Sphere,
	Box,
	Capsule,
	SocketSweep
};

/** Geometry is in centimeters. RepeatIntervalMs controls per-target eligibility across samples. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillHitDefinition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Id;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillHitShape Shape = EDreamSkillHitShape::Sphere;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Origin;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Socket;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName From;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName To;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "0", Units = "cm"))
	float RadiusCm = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "0", Units = "cm"))
	float HalfHeightCm = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FVector HalfExtentCm = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "1"))
	int32 Samples = 1;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FString Power;

	/** Zero means once per target for the entire hit event. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "0", Units = "ms"))
	int32 RepeatIntervalMs = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Filter;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Effect;
};

/** A point query or a half-open sampling interval on one action. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillHitEvent
{
	GENERATED_BODY()

	/** Definition ID, scoped to the skill. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Hit;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "0", Units = "ms"))
	int32 StartMs = 0;

	/** INDEX_NONE means a single sample at StartMs. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Units = "ms"))
	int32 EndMs = INDEX_NONE;

	/** Zero uses the hit definition's sample count for a range. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "0", Units = "ms"))
	int32 EveryMs = 0;

	/** Optional persistent event ID. Anonymous events are local to this version. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Id;
};

UENUM(BlueprintType)
enum class EDreamSkillMotionSource : uint8
{
	RootMotion,
	Warp,
	RootMotionSource
};

/** Exclusive writes per axis. Warp adjusts the animation's root motion instead of adding a second displacement. */
USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillMotion
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillMotionSource Source = EDreamSkillMotionSource::RootMotion;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "0", Units = "ms"))
	int32 StartMs = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "1", Units = "ms"))
	int32 EndMs = 0;

	/** Bit mask of controlled axes. X = 1, Y = 2, Z = 4, yaw = 8. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (Bitmask))
	int32 Axes = 3;

	/** Warp target or named direction for a root motion source. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Target;

	/** Optional normalized cumulative displacement curve. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Curve;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "0", Units = "cm"))
	float DistanceCm = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill", meta = (ClampMin = "0", Units = "cm"))
	float StopDistanceCm = 0.f;
};

USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillRoute
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName From;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FDreamSkillTransition Edge;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FGuid StableId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bOverride = false;
};

USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillClip
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Track;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Channel;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Verb;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FString Arguments;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	int32 StartMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	int32 EndMs = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FGuid StableId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bPresentation = false;
};

USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillProjectile
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Id;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Actor;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Filter;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Effect;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Policy;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	float SpeedCmPerSecond = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	int32 LifetimeMs = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FString Power;
};

USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillHandler
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Event;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Subject;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Once;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FString> Calls;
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

	/** Authored anchors after frame, percent and offset resolution. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, int32> Markers;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FDreamSkillPairSpec Pair;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FDreamSkillViewSpec View;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FDreamSkillCameraRig CameraRig;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FDreamSkillSpaceSpec Space;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillEffect> Effects;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillTrack> Tracks;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillTransition> Transitions;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillHitEvent> HitEvents;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillMotion> Motions;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FGuid StableId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FString Stage;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FName> Roles;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FDreamSkillRoleDeclaration> RoleDeclarations;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FString> Snapshot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillClip> Clips;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillHandler> Handlers;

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

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillHitDefinition> Hits;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FName> TagNames;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FName> BlockedTagNames;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FString> Parameters;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FName> ParameterTypes;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FString> Requirements;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FString> Trigger;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillProjectile> Projectiles;

	const FDreamSkillHitDefinition* FindHit(FName HitId) const;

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

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FName> Roles;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FDreamSkillRoleDeclaration> RoleDeclarations;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FDreamSkillRoute> Routes;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FString Fingerprint;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FString SourceFile;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName AnimBlueprint;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName AnimSet;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FString> ChannelSettings;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, FString> InputGroups;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FString> Dependencies;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TArray<FString> DeferredBindings;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	TMap<FName, TObjectPtr<UDataAsset>> Stages;

	/** A named backend uses a single DSL identifier. An unset backend remains optional. */
	static bool IsBackendName(FName Name);
	const FDreamSkillDefinition* FindSkill(FName Slot) const;
	bool Validate(FString& Error) const;
};
