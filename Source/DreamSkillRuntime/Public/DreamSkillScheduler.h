// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Engine/EngineBaseTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "DreamSkillScheduler.generated.h"

class UDreamSkillComponent;
class UDreamSkillScheduler;

USTRUCT()
struct FDreamSkillDispatchTick : public FTickFunction
{
	GENERATED_BODY()

	UDreamSkillScheduler* Owner = nullptr;
	virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread,
		const FGraphEventRef& MyCompletionGraphEvent) override;
	virtual FString DiagnosticMessage() override;
};

template<>
struct TStructOpsTypeTraits<FDreamSkillDispatchTick> : TStructOpsTypeTraitsBase2<FDreamSkillDispatchTick>
{
	enum { WithCopy = false };
};

/** A game-thread work list for active, world-clock skill hosts. One DuringPhysics tick per
 * world, disabled when the list is empty. No ownership of actors, casts or driver resources. */
UCLASS()
class DREAMSKILLRUNTIME_API UDreamSkillScheduler final : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	int32 NumScheduled() const { return Count; }
	/** Cumulative counters survive empty frames. Record differences around a measurement. */
	uint64 NumDispatches() const { return Dispatches; }
	uint64 NumVisits() const { return Visits; }
	uint64 NumSamples() const { return Samples; }
	uint64 NumDriverSamples() const { return DriverSamples; }
	bool IsDispatchEnabled() const { return Tick.IsTickFunctionRegistered() && Tick.IsTickFunctionEnabled(); }
	virtual void Deinitialize() override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	friend struct FDreamSkillDispatchTick;
	friend class UDreamSkillComponent;
	bool Wake(UDreamSkillComponent& Host);
	void Sleep(UDreamSkillComponent& Host);
	void Dispatch(float DeltaTime, ELevelTick TickType);

	FDreamSkillDispatchTick Tick;
	TArray<TWeakObjectPtr<UDreamSkillComponent>> Entries;
	int32 Count = 0;
	uint64 Dispatches = 0, Visits = 0, Samples = 0, DriverSamples = 0;
	bool bDispatching = false, bStopped = false;
};
