// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillScheduler.h"
#include "DreamSkillComponent.h"
#include "DreamSkillProfiler.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

DECLARE_DWORD_COUNTER_STAT(TEXT("Scheduled host updates"), STAT_DreamSkillHostUpdates, STATGROUP_DreamSkill);

void FDreamSkillDispatchTick::ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type,
	const FGraphEventRef&)
{
	if (IsValid(Owner)) { Owner->Dispatch(DeltaTime, TickType); }
}

FString FDreamSkillDispatchTick::DiagnosticMessage()
{
	return TEXT("DreamSkill.WorldDispatch");
}

bool UDreamSkillScheduler::DoesSupportWorldType(EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

bool UDreamSkillScheduler::Wake(UDreamSkillComponent& Host)
{
	if (bStopped || GetWorld()->bIsTearingDown || !GetWorld()->PersistentLevel) { return false; }
	if (Host.SchedulerIndex != INDEX_NONE) { return Host.Scheduler.Get() == this; }
	if (!Tick.IsTickFunctionRegistered())
	{
		Tick.Owner = this;
		Tick.bCanEverTick = true;
		Tick.TickGroup = TG_DuringPhysics;
		Tick.EndTickGroup = TG_DuringPhysics;
		Tick.SetTickFunctionEnable(false);
		Tick.RegisterTickFunction(GetWorld()->PersistentLevel);
		if (!Tick.IsTickFunctionRegistered()) { return false; }
	}
	Host.Scheduler = this;
	Host.SchedulerIndex = Entries.Add(&Host);
	if (++Count == 1 && !bDispatching) { Tick.SetTickFunctionEnable(true); }
	return true;
}

void UDreamSkillScheduler::Sleep(UDreamSkillComponent& Host)
{
	const int32 Index = Host.SchedulerIndex;
	Host.SchedulerIndex = INDEX_NONE;
	Host.Scheduler.Reset();
	if (!Entries.IsValidIndex(Index)) { return; }
	--Count;
	if (bDispatching)
	{
		// A callback may stop the current host, retire a later one, or append replacements.
		// Never swap a new cast into this pass or move a not-yet-visited host behind the cursor.
		Entries[Index].Reset();
		return;
	}
	Entries.RemoveAtSwap(Index, 1, EAllowShrinking::No);
	if (Entries.IsValidIndex(Index))
	{
		if (auto* Moved = Entries[Index].Get()) { Moved->SchedulerIndex = Index; }
	}
	if (!Count) { Tick.SetTickFunctionEnable(false); }
}

void UDreamSkillScheduler::Dispatch(float DeltaTime, ELevelTick TickType)
{
	if (bDispatching || bStopped || !Count || TickType == LEVELTICK_PauseTick || TickType == LEVELTICK_TimeOnly ||
		!FMath::IsFinite(DeltaTime) || DeltaTime <= 0.f) { return; }
	DSK_PROFILE_SCOPE(Dispatch);
	TGuardValue<bool> DispatchGuard(bDispatching, true);
	++Dispatches;
#if STATS
	const uint64 StartingVisits = Visits;
#endif
	const int32 Limit = Entries.Num();
	for (int32 Index = 0; Index < Limit && !bStopped; ++Index)
	{
		auto* Host = Entries[Index].Get();
		if (!Host)
		{
			if (!Entries[Index].IsExplicitlyNull()) { --Count; Entries[Index].Reset(); }
			continue;
		}
		if (!Host->IsRegistered() || Host->GetWorld() != GetWorld() || !Host->bWantsTick || Host->IsRouted())
		{
			Sleep(*Host);
			continue;
		}
		// Runtime tick policy setters are not virtual. If a project adds an interval,
		// changes groups or acquires prerequisites, hand off before consuming this frame.
		if (!Host->CanSchedule())
		{
			Host->SetComponentTickEnabled(true);
			continue;
		}
		auto* Actor = Host->GetOwner();
		if (!IsValid(Actor) || Actor->IsActorBeingDestroyed()) { Sleep(*Host); continue; }
		if (TickType == LEVELTICK_ViewportsOnly && !Host->bTickInEditor && !Actor->ShouldTickIfViewportsOnly()) { continue; }
		++Visits;
		Host->TickSkill(DeltaTime * Actor->CustomTimeDilation, this);
	}
#if STATS
	INC_DWORD_STAT_BY(STAT_DreamSkillHostUpdates, Visits - StartingVisits);
#endif
	if (bStopped) { return; }
	if (Count != Entries.Num())
	{
		int32 Next = 0;
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			if (auto* Host = Entries[Index].Get())
			{
				Host->SchedulerIndex = Next;
				if (Next != Index) { Entries[Next] = Entries[Index]; }
				++Next;
			}
		}
		Entries.SetNum(Next, EAllowShrinking::No);
		Count = Next;
	}
	if (!Count) { Tick.SetTickFunctionEnable(false); }
}

void UDreamSkillScheduler::Deinitialize()
{
	bStopped = true;
	if (Tick.IsTickFunctionRegistered()) { Tick.UnRegisterTickFunction(); }
	Tick.Owner = nullptr;
	for (auto& Weak : Entries)
	{
		if (auto* Host = Weak.Get())
		{
			Host->Scheduler.Reset();
			Host->SchedulerIndex = INDEX_NONE;
		}
	}
	Count = 0;
	Entries.Empty();
	Super::Deinitialize();
}

bool UDreamSkillComponent::UseWorldScheduler(bool bEnabled)
{
	if (bBusy || Active || Pending || IsRouted()) { return false; }
	bUseWorldScheduler = bEnabled;
	return true;
}

void UDreamSkillComponent::SetAutoAdvance(bool bEnabled)
{
	bAutoAdvance = bEnabled;
	if (!bBusy) { RefreshScheduling(); }
}

bool UDreamSkillComponent::CanSchedule() const
{
	// Keep engine-managed ticks for custom subclasses, streaming levels, modified
	// groups, pause policies, intervals or prerequisites. These are not interchangeable.
	const auto* World = GetWorld();
	return bUseWorldScheduler && GetClass() == UDreamSkillComponent::StaticClass() && World && IsRegistered()
		&& GetOwner() && GetOwner()->GetLevel() == World->PersistentLevel
		&& PrimaryComponentTick.IsTickFunctionRegistered() && PrimaryComponentTick.bCanEverTick
		&& PrimaryComponentTick.TickGroup == TG_DuringPhysics && PrimaryComponentTick.EndTickGroup <= TG_DuringPhysics
		&& !PrimaryComponentTick.bTickEvenWhenPaused && !PrimaryComponentTick.bDispatchManually
		&& PrimaryComponentTick.TickInterval == 0.f && PrimaryComponentTick.bAllowTickOnDedicatedServer
		&& !PrimaryComponentTick.bHighPriority && !PrimaryComponentTick.bRunOnAnyThread
		&& PrimaryComponentTick.GetPrerequisites().IsEmpty();
}

void UDreamSkillComponent::RegisterComponentTickFunctions(bool bRegister)
{
	if (!bRegister)
	{
		if (auto* WorldClock = Scheduler.Get()) { WorldClock->Sleep(*this); }
	}
	Super::RegisterComponentTickFunctions(bRegister);
	if (bRegister && bWantsTick) { SetComponentTickEnabled(true); }
}

void UDreamSkillComponent::RefreshScheduling()
{
	const bool bNeeded = !IsRouted() && (HasPending() || (bAutoAdvance && IsActiveSkill()));
	if (bWantsTick != bNeeded || (bNeeded && !IsComponentTickEnabled())) { SetComponentTickEnabled(bNeeded); }
}

void UDreamSkillComponent::SetComponentTickEnabled(bool bEnabled)
{
	bWantsTick = bEnabled;
	if (bEnabled && !IsRouted() && (Active || Pending) && CanSchedule())
	{
		if (auto* WorldClock = GetWorld()->GetSubsystem<UDreamSkillScheduler>(); WorldClock && WorldClock->Wake(*this))
		{
			Super::SetComponentTickEnabled(false);
			return;
		}
	}
	if (auto* WorldClock = Scheduler.Get()) { WorldClock->Sleep(*this); }
	Super::SetComponentTickEnabled(bEnabled);
}

bool UDreamSkillComponent::IsComponentTickEnabled() const
{
	return IsWorldScheduled() || Super::IsComponentTickEnabled();
}
