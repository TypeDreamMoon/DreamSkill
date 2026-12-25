// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "DreamSkillBackend.h"
#include "DreamSkillEligibility.h"
#include "DreamSkillControls.h"
#include "DreamSkillSession.h"
#include "DreamSkillComponent.generated.h"

struct FDreamSkillSession;
class UStateTree;
class UDreamSkillTreeBridge;
class UDreamSkillScheduler;
class UDreamSkillCombatDriver;
struct FDreamSkillPreparedCombat;
class UDreamSkillAnimationDriver;
class UDreamSkillPresentationDriver;
struct FDreamSkillNotice;
struct FDreamSkillPreparedAnimation;

struct DREAMSKILLRUNTIME_API FDreamSkillSnapshot
{
	FName Slot;
	FDreamSkillActionHandle Handle;
	int32 LocalMs = 0;
	float MovementScale = 1.f;
	TArray<FName> OpenWindows;
	FGuid PendingId;
	bool bRecovering = false;
};

/** Authority-side execution host. The caller selects transitions. Only a committed result takes ownership. */
UCLASS(ClassGroup=(DreamSkill), meta=(BlueprintSpawnableComponent))
class DREAMSKILLRUNTIME_API UDreamSkillComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UDreamSkillComponent();
	bool Equip(UDreamSkillSet* Set, UDreamSkillBackend* Adapter, FString& Error);
	void Unequip();
	/** Install an authoritative resolver after Equip. Share the same table for all competing writers. */
	bool BindRoles(FDreamSkillRoleProvider Provider, TSharedPtr<FDreamSkillLeaseTable> Shared = {});
	FDreamSkillSessionSnapshot SessionSnapshot() const;
	bool ReadRole(const FDreamSkillActionHandle& Expected, FName Name, TArray<FDreamSkillRoleValue>& Values) const;
	/** For gameplay signals outside the action timeline. Hit requires a unique authoritative occurrence ID. */
	bool ResolveRoles(const FDreamSkillActionHandle& Expected, EDreamSkillRoleTiming Timing, FGuid Occurrence);
	bool TransferTemporary(const FDreamSkillActionHandle& Expected, FName Name, uint64 Id, uint32 Generation);
	bool MapClock(const FDreamSkillActionHandle& Expected, EDreamSkillClock Domain, EDreamSkillClock Source, int32 RatePermille, FString& Error);
	bool PauseClock(const FDreamSkillActionHandle& Expected, EDreamSkillClock Domain, bool bPaused);
	bool SampleClocks(const FDreamSkillActionHandle& Expected, int64 AtUs, FDreamSkillClockSample& Out, FString& Error) const;
	/** Stage a complete compatible publication. Routed casts change versions only on returning to Idle. */
	bool QueueRevision(const UDreamSkillSet& NewSet, UStateTree* Tree, FString& Error);
	bool IsRouted() const { return ClockOwner.IsValid(); }
	bool MatchesSource(FName Id, const FString& Source) const { return Backend && SetId == Id && SetSource == Source; }
	bool HasQueuedRevision() const { return NextSet != nullptr; }
	int32 Revision() const { return SetVersion; }
	FString Fingerprint() const { return EquippedFingerprint; }
	bool BindPresentation(UDreamSkillPresentationDriver* Driver, const UDreamSkillSet& Set);
	void NotifyPresentation(const FDreamSkillNotice& Notice);
	void InterruptPresentation();
	/** Optional, idle-only. The component must belong to the same authoritative actor. */
	bool BindCombat(UDreamSkillCombatDriver* Driver);
	UDreamSkillCombatDriver* Combat() const { return CombatDriver; }
	/** Attach after Equip while idle. Pass nullptr to return to clock-only execution. */
	bool BindAnimation(UDreamSkillAnimationDriver* Driver, const UDreamSkillSet& Set);
	FName Query(FName Slot, const FDreamSkillContext& Context = {}) const;
	FDreamSkillReply Request(FName Slot, const FDreamSkillContext& Context = {});
	FDreamSkillReply Trigger(FName Slot, const FDreamSkillContext& Context, double Roll);
	FDreamSkillReply EnterAction(const FDreamSkillActionHandle& Expected, FName Action);
	bool Stop(const FDreamSkillActionHandle& Expected, bool bCancelled = true);
	bool Recover();
	bool AdvanceTo(const FDreamSkillActionHandle& Expected, int32 LocalMs);
	void AdvancePending(int32 DeltaMs);

	bool IsActiveSkill() const { return Active.IsValid(); }
	bool IsRecovering() const { return bRecovering; }
	bool HasPending() const { return Pending.IsSet(); }
	FName ActiveSlot() const { return Foreground; }
	FDreamSkillActionHandle Current() const { return Active ? Active->GetHandle() : FDreamSkillActionHandle{}; }
	FDreamSkillSnapshot Snapshot() const;
	bool IsInputBlocked(FName Trigger) const;
	/** Apply to movement input, not root motion or projectile speed. */
	float MoveScale() const;
	int32 TimeoutMs = 1000;
	/** Turn off when driving the clock manually. AdvanceTo samples only, Tick completes at duration. */
	bool bAutoAdvance = true;
	/** Use this setter when changing clock policy during a cast, so a sleeping host can wake. */
	void SetAutoAdvance(bool bEnabled);
	/** Idle-only opt out for projects requiring custom tick dependencies or tick order. */
	bool UseWorldScheduler(bool bEnabled);
	bool IsWorldScheduled() const { return SchedulerIndex != INDEX_NONE; }
	virtual void SetComponentTickEnabled(bool bEnabled) override;
	virtual bool IsComponentTickEnabled() const override;

	DECLARE_MULTICAST_DELEGATE_OneParam(FLifecycle, FDreamSkillActionHandle);
	FLifecycle OnStarted, OnActionEntered, OnFinished, OnElapsed;
	/** Ordered foreground crossings, before gameplay at the same timestamp. Observers never pay or apply hits. */
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FMarker, FDreamSkillActionHandle, FName, int32);
	FMarker OnMarker;
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FDecision, FGuid, FDreamSkillActionHandle, FDreamSkillReply);
	FDecision OnDecision;
#if WITH_EDITOR
	/** PIE observers must only copy data. Never call gameplay code from these callbacks. */
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FDebugEvent, FName, FName, FName);
	FDebugEvent OnDebugEvent;
	/** Optional project-specific readout. Use weak captures. Invoked only by the inspector. */
	TFunction<void(TMap<FName, float>&)> ReadDebugResources;
	const UDreamSkillBackend* DebugBackend() const { return Backend; }
	FName DebugSet() const { return SetId; }
	const UDreamSkillAnimationDriver* DebugAnimation() const { return AnimationDriver; }
	const UDreamSkillPresentationDriver* DebugPresentation() const { return Presentation; }
	UActorComponent* DebugRouter() const { return ClockOwner.Get(); }
#endif
	/** With presentation bound, Execute receives only gameplay calls. False reports a post-commit fault. */
	TFunction<bool(const FDreamSkillRequest&, const TArray<FString>&)> Execute;

protected:
	virtual void RegisterComponentTickFunctions(bool bRegister) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;

private:
	friend class UDreamSkillScheduler;
	TWeakObjectPtr<UDreamSkillScheduler> Scheduler;
	int32 SchedulerIndex = INDEX_NONE;
	bool bUseWorldScheduler = true;
	bool bWantsTick = false;
	bool CanSchedule() const;
	void RefreshScheduling();
	void TickSkill(float DeltaTime, UDreamSkillScheduler* Counters);
	friend struct FDreamSkillBackendRegistry;
	friend class FDreamSkillTrackRun;
	TSharedPtr<class FDreamSkillTrackRun> TrackRun;
	friend class UDreamSkillRouter;
	friend class UDreamSkillCombatDriver;
	TArray<TPair<FName, int32>> Markers;
	int32 NextMarker = 0, ActiveDurationMs = 0;
	bool NeedsDispatch(int32 ThroughMs) const;
	void BeginMarkers(const FDreamSkillAction& Action);
	bool CrossMarkers(const FDreamSkillActionHandle& Expected, double ThroughMs);
	friend struct FDreamSkillInteraction;
	friend class UDreamSkillPairParticipant;
	bool InterruptPair(const FDreamSkillActionHandle& Expected, bool bForced);
	bool bPairAbort = false;
	// A running router is the sole clock source, including pending deadlines.
	TWeakObjectPtr<UActorComponent> ClockOwner;
	FString EquippedFingerprint;
	int32 EquippedFrameRate = 60;
	int32 SetVersion = 0;
	FName SetId;
	FString SetSource;
	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillSet> NextSet;
	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillTreeBridge> NextBridge;
	TMap<FName, TSharedPtr<FDreamSkillPublication>> NextDefinitions;
	FDreamSkillControls NextControls;
	void TryInstallRevision();
	void DropRevision();
	FDreamSkillControls Controls;
	FDreamSkillReply RequestAt(FName Slot, FName Action, const FDreamSkillContext& Context);

	TMap<FName, FDreamSkillRoleDeclaration> SetRoles;
	FDreamSkillRoleProvider RoleProvider;
	TSharedPtr<FDreamSkillLeaseTable> RoleLeases;
	TSharedPtr<FDreamSkillSession> Session;
	struct FAttempt
	{
		FDreamSkillRequest Data;
		TSharedPtr<FDreamSkillSession> CandidateSession;
		TSharedPtr<FDreamSkillTrackRun> Tracks;
		TSharedPtr<FDreamSkillPreparedAnimation> Animation;
		TSharedPtr<FDreamSkillPreparedCombat> Combat;
		TUniquePtr<FDreamSkillExecution> Candidate;
		FDreamSkillActionHandle Previous;
	};
	struct FScope
	{
		UDreamSkillComponent& Host;
		explicit FScope(UDreamSkillComponent& In) : Host(In) { Host.bBusy = true; }
		~FScope();
	};

	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillBackend> Backend;
	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillAnimationDriver> AnimationDriver;
	bool bPlayingAnimation = false;
	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillCombatDriver> CombatDriver;
	UPROPERTY(Transient)
	TObjectPtr<UDreamSkillPresentationDriver> Presentation;
	int64 ElapsedBeforeAction = 0;
	bool AdvanceClock(const FDreamSkillActionHandle& Expected, int32 LocalMs);
	bool DispatchCombat(const FDreamSkillActionHandle& Expected, double ExclusiveCutoffMs);
	TMap<FName, TSharedPtr<FDreamSkillPublication>> Equipped;
	TUniquePtr<FDreamSkillExecution> Active;
	TOptional<FAttempt> Pending;
	FDreamSkillEligibility Eligibility;
	FName Foreground;
	FGuid OwnerId;
	int32 RemainingMs = 0;
	double FractionMs = 0;
	FDreamSkillActionHandle ElapsedHandle;
	bool bBusy = false, bRecovering = false, bResetRequested = false;
	TOptional<bool> DeferredEnd;

	FName Prepare(FAttempt& Attempt, FName Slot, const FDreamSkillContext& Context, bool bPassive, FName InitialAction = NAME_None) const;
	FName OpenSession(FAttempt& Attempt) const;
	FName Check(FAttempt& Attempt) const;
	FDreamSkillReply Submit(FAttempt&& Attempt);
	FDreamSkillReply Resolve(FAttempt&& Attempt, FDreamSkillReply Reply);
	FDreamSkillReply Reject(FName Reason) const;
	void Receive(FGuid Id, FDreamSkillActionHandle Handle, FDreamSkillReply Reply);
	void Ended(FDreamSkillActionHandle Handle, bool bCancelled);
	void Close(bool bCancelled, bool bNotifyBackend);
	void AbortPending();
	void ResetHost();
};
