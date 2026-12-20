// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillTrainingProbe.h"

#if !UE_BUILD_SHIPPING
#include "DreamSkillBackendRegistry.h"
#include "DreamSkillCombatComponent.h"
#include "DreamSkillComponent.h"
#include "DreamSkillMinimalBackend.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Training
{
	static FDelegateHandle Probe;

	static bool Melee(UWorld& World, UDreamSkillSet* Set)
	{
		auto* Player = World.SpawnActor<AActor>();
		auto* Victim = World.SpawnActor<AActor>();
		if (!Player || !Victim) { return false; }
		ON_SCOPE_EXIT { Player->Destroy(); Victim->Destroy(); };
		auto* Root = NewObject<USceneComponent>(Player);
		Player->SetRootComponent(Root);
		Root->RegisterComponent();
		auto* Body = NewObject<UCapsuleComponent>(Victim);
		Victim->SetRootComponent(Body);
		Body->InitCapsuleSize(30, 88);
		Body->SetGenerateOverlapEvents(false);
		Body->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Body->SetCollisionObjectType(ECC_Pawn);
		Body->SetCollisionResponseToAllChannels(ECR_Block);
		Body->SetWorldLocation(FVector(170, 0, 0));
		Body->RegisterComponent();

		auto* Host = NewObject<UDreamSkillComponent>(Player);
		Host->RegisterComponent();
		Host->bAutoAdvance = false;
		FString Error;
		if (!FDreamSkillBackendRegistry::Equip(*Host, Set, Error)) { return false; }
		auto* Combat = NewObject<UDreamSkillCombatComponent>(Player);
		Combat->RegisterComponent();
		Combat->CanTarget = [Victim](FName Filter, AActor& Other) { return Filter == TEXT("Enemy") && &Other == Victim; };
		Combat->TargetId = [Victim](AActor& Other) -> uint64 { return &Other == Victim ? 1 : 0; };
		int32 HP = 100, Hits = 0;
		Combat->ApplyEffect = [&](const FDreamSkillImpact& Hit)
		{
			if (Hit.Effect != TEXT("GE_Damage") || Hit.Target.Get() != Victim || Hit.AtMs != 160. || Hit.Power != 20.f) { return false; }
			HP -= FMath::RoundToInt(Hit.Power);
			++Hits;
			return true;
		};
		if (!Combat->Bind(Host) || !Host->Request(TEXT("Strike")).Committed()) { return false; }
		const auto Ticket = Host->Current();
		const bool Good = Host->AdvanceTo(Ticket, 159) && HP == 100 && Host->AdvanceTo(Ticket, 160) && HP == 80 &&
			Host->AdvanceTo(Ticket, 480) && HP == 80 && Hits == 1 && Host->Stop(Ticket, false);
		UE_LOG(LogTemp, Display, TEXT("DSKTRAIN Melee backend=%s hp=%d hits=%d verified=%d"), *Set->Backend.ToString(), HP, Hits, int32(Good));
		Host->Unequip();
		return Good;
	}

	static bool Door(UWorld& World, UDreamSkillSet* Set)
	{
		auto* Actor = World.SpawnActor<AActor>();
		if (!Actor) { return false; }
		ON_SCOPE_EXIT { Actor->Destroy(); };
		auto* Leaf = NewObject<UBoxComponent>(Actor);
		Actor->SetRootComponent(Leaf);
		Leaf->InitBoxExtent(FVector(8, 50, 95));
		Leaf->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Leaf->RegisterComponent();
		auto* Host = NewObject<UDreamSkillComponent>(Actor);
		Host->RegisterComponent();
		Host->bAutoAdvance = false;
		auto* Backend = NewObject<UDreamSkillMinimalBackend>(Host);
		FString Error;
		if (!Host->Equip(Set, Backend, Error)) { return false; }
		Host->Execute = Backend->MakeExecutor();
		if (Host->Query(TEXT("Unlock")) != TEXT("MissingEffect")) { return false; }
		int32 Events = 0;
		Backend->Effects.Add(TEXT("Emit(Door.Unlocked)"), [&](const FDreamSkillRequest&)
		{
			++Events;
			Leaf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Leaf->SetWorldRotation(FRotator(0, 90, 0));
			return true;
		});
		if (!Host->Request(TEXT("Unlock")).Committed()) { return false; }
		const auto Ticket = Host->Current();
		const bool Good = Host->AdvanceTo(Ticket, 250) && Host->Stop(Ticket, false) && Events == 1 &&
			FMath::IsNearlyEqual(Leaf->GetComponentRotation().Yaw, 90., .01) && !Leaf->IsCollisionEnabled();
		UE_LOG(LogTemp, Display, TEXT("DSKTRAIN Door backend=%s events=%d yaw=%.2f collision=%d verified=%d"),
			*Set->Backend.ToString(), Events, Leaf->GetComponentRotation().Yaw, int32(Leaf->IsCollisionEnabled()), int32(Good));
		Host->Unequip();
		return Good;
	}

	static void Run(UWorld* World)
	{
		if (!World || !World->IsGameWorld() || World->GetNetMode() != NM_Standalone) { return; }
		DisableProbe();
		const auto* Combat = TEXT("/Game/DreamTraining/TrainingMelee.TrainingMelee");
		const auto* Interaction = TEXT("/Game/DreamTraining/TrainingDoor.TrainingDoor");
		auto* MeleeSet = LoadObject<UDreamSkillSet>(nullptr, Combat);
		auto* DoorSet = LoadObject<UDreamSkillSet>(nullptr, Interaction);
		auto Gas = IPluginManager::Get().FindPlugin(TEXT("GameplayAbilities"));
		const bool bGAS = (Gas && Gas->IsEnabled()) || FModuleManager::Get().IsModuleLoaded(TEXT("GameplayAbilities"));
		const bool bCombat = MeleeSet && Melee(*World, MeleeSet);
		const bool bDoor = DoorSet && Door(*World, DoorSet);
		const bool bGood = bCombat && bDoor && !bGAS;
		UE_LOG(LogTemp, Display, TEXT("DSKTRAIN %s cooked=%d gas=%d melee=%d door=%d"),
			bGood ? TEXT("PASS") : TEXT("FAIL"), int32(FPlatformProperties::RequiresCookedData()), int32(bGAS), int32(bCombat), int32(bDoor));
		FPlatformMisc::RequestExitWithStatus(false, bGood ? 0 : 1);
	}

	void EnableProbe()
	{
		if (!GIsEditor && IsRunningGame() && !IsRunningCommandlet() && FParse::Param(FCommandLine::Get(), TEXT("DreamSkillTrainingProbe")))
		{
			Probe = FCoreUObjectDelegates::PostLoadMapWithWorld.AddStatic(Run);
		}
	}

	void DisableProbe()
	{
		if (Probe.IsValid()) { FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(Probe); Probe.Reset(); }
	}
}
#endif
