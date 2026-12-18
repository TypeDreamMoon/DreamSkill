// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPtr.h"

class AActor;
class ULocalPlayer;
class USkeletalMeshComponent;
class UStaticMeshComponent;
class UTextureRenderTarget2D;
class UWorld;
struct FMinimalViewInfo;

struct DREAMSKILLREALM_API FDreamSkillRealmSnapshot
{
	/** Live totals for the host game instance, including other consumers. */
	int32 Active = 0, Pending = 0, Actors = 0, Views = 0;
	int64 Bytes = 0;
	/** Per-play counters retained after release until the next Prepare. */
	int32 Captures = 0, Confirmations = 0, Shows = 0, Hides = 0, Advances = 0;
	double Seconds = 0.;
	uint64 Serial = 0;
	bool bQueued = false, bPendingFrame = false, bReady = false, bShown = false, bStageOwned = false;
};

/** One local viewer and one exclusive presentation world. All operations are game-thread only. */
class DREAMSKILLREALM_API FDreamSkillRealm
{
public:
	FDreamSkillRealm() = default;
	~FDreamSkillRealm();
	FDreamSkillRealm(const FDreamSkillRealm&) = delete;
	FDreamSkillRealm& operator=(const FDreamSkillRealm&) = delete;

	static bool Available();
	bool Prepare(UObject* Owner, ULocalPlayer* Viewer, USkeletalMeshComponent* Mesh, UStaticMeshComponent* Weapon,
		TSoftObjectPtr<UWorld> Map, const FTransform& SourceToRealm, FIntPoint Size, FString& Error);
	bool WorldReady() const;
	bool Failed() const;
	FString LastError() const;
	/** Borrowed until release, invalidation or world change. */
	UWorld* World() const;
	AActor* Proxy() const;
	bool Follow();
	bool TakeOver();
	bool SetStagePose(const FTransform& MeshWorld, TConstArrayView<FTransform> LocalBones);
	bool MatchCamera(const FMinimalViewInfo& Host, FMinimalViewInfo& Realm) const;
	bool Advance(int32 AbsoluteMs);
	bool Capture(const FMinimalViewInfo& RealmPOV);
	/** GPU completion does not imply content readiness. Verify before confirming this serial. */
	UTextureRenderTarget2D* Candidate(uint64& Serial) const;
	bool Confirm(uint64 Serial);
	UTextureRenderTarget2D* Output() const;
	bool Ready() const;
	bool Show();
	bool IsShown() const;
	void Hide();
	void Release();
	FDreamSkillRealmSnapshot Snapshot() const;

private:
	struct FState;
	TSharedPtr<FState> State;
};
