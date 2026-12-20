// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillPulseProbe.h"

#if !UE_BUILD_SHIPPING
#include "DreamSkillBackendRegistry.h"
#include "DreamSkillComponent.h"
#include "DreamSkillTrackRegistry.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"

namespace UE::DreamSkill::Pulse
{
	// Local opt-in cooked-game verification. The normal sample does not load anything synchronously.
	static FDelegateHandle Probe;
	static TWeakObjectPtr<AActor> Subject;
	static TArray<FString> Trace;

	void Observe(FName Phase, const FDreamSkillTrackContext& Context)
	{
		if (Subject.IsValid() && Subject.Get() == Context.Owner.Get())
		{
			Trace.Add(FString::Printf(TEXT("%s@%d%s"), *Phase.ToString(), Context.TimeMs, Context.bCancelled ? TEXT("!") : TEXT("")));
		}
	}

	static bool Exercise(AActor& Actor, UDreamSkillSet& Set)
	{
		FString Error;
		auto* Host = NewObject<UDreamSkillComponent>(&Actor);
		Host->bAutoAdvance = false;
		Host->RegisterComponent();
		if (!FDreamSkillBackendRegistry::Equip(*Host, &Set, Error))
		{
			UE_LOG(LogTemp, Error, TEXT("DSKPULSE equip %s"), *Error);
			return false;
		}
		Trace.Reset();
		Subject = &Actor;
		auto Cast = [&](bool bInterrupt)
		{
			if (!Host->Request(TEXT("Strike")).Committed()) { return false; }
			const auto Handle = Host->Current();
			return Host->AdvanceTo(Handle, 350) && (bInterrupt || Host->AdvanceTo(Handle, 1000))
				&& Host->Stop(Handle, bInterrupt) && !Host->IsActiveSkill();
		};
		const bool bProject = Set.Backend == TEXT("PulseProject");
		bool Good = Cast(false);
		if (bProject)
		{
			Good = Good && Cast(true) && Host->Recover() && Host->Query(TEXT("Strike")) == TEXT("NoCharges");
		}
		const FString Events = FString::Join(Trace, TEXT(","));
		const FString Expected = bProject ? TEXT("Begin@100,Sample@350,End@800,Begin@100,Sample@350,End@350!") :
			TEXT("Begin@100,Sample@350,End@800");
		Good &= Events == Expected;
		UE_LOG(LogTemp, Display, TEXT("DSKPULSE backend=%s events=%s verified=%d"), *Set.Backend.ToString(), *Events, int32(Good));
		Subject.Reset();
		Host->Unequip();
		Host->DestroyComponent();
		return Good;
	}

	static void Run(UWorld* World)
	{
		if (!World || !World->IsGameWorld() || World->GetNetMode() != NM_Standalone) { return; }
		DisableProbe();
		const bool bGas = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillExpectGAS"));
		auto* Set = LoadObject<UDreamSkillSet>(nullptr, TEXT("/Game/DreamTrackProbe/Tracks.Tracks"));
		const auto* Skill = Set ? Set->FindSkill(TEXT("Strike")) : nullptr;
		const auto* Action = Skill ? Skill->FindAction(TEXT("Swing")) : nullptr;
		const bool bSchema = Action && Action->Tracks.Num() == 1 && Action->Tracks[0].Params.FindRef(TEXT("Count")).Number == 3 &&
			Action->Tracks[0].Params.FindRef(TEXT("Radius")).Number == 80 && Set->Backend == TEXT("PulseProject");
		const auto Abilities = IPluginManager::Get().FindPlugin(TEXT("GameplayAbilities"));
		const bool Enabled = Abilities.IsValid() && Abilities->IsEnabled();
		const bool Loaded = FModuleManager::Get().IsModuleLoaded(TEXT("GameplayAbilities"));
		const bool Adapter = FModuleManager::Get().IsModuleLoaded(TEXT("DreamSkillGAS")) &&
			FDreamSkillBackendRegistry::IsRegistered(TEXT("GAS"));
		bool Good = Enabled == bGas && Loaded == bGas && Adapter == bGas && bSchema;
		auto* Actor = World->SpawnActor<AActor>();
		Good = Good && Actor && Exercise(*Actor, *Set);
		if (Good && bGas)
		{
			auto* Type = FindObject<UClass>(nullptr, TEXT("/Script/GameplayAbilities.AbilitySystemComponent"));
			auto* ASC = Type ? NewObject<UActorComponent>(Actor, Type, NAME_None, RF_Transient) : nullptr;
			if (ASC) { ASC->RegisterComponent(); }
			auto* WithAbility = DuplicateObject<UDreamSkillSet>(Set, GetTransientPackage());
			WithAbility->Backend = TEXT("GAS");
			Good = ASC && Exercise(*Actor, *WithAbility);
		}
		if (Actor) { Actor->Destroy(); }
		UE_LOG(LogTemp, Display, TEXT("DSKPULSE %s cooked=%d gameplayEnabled=%d gameplayLoaded=%d adapter=%d schema=%d"),
			Good ? TEXT("PASS") : TEXT("FAIL"), int32(FPlatformProperties::RequiresCookedData()),
			int32(Enabled), int32(Loaded), int32(Adapter), int32(bSchema));
		FPlatformMisc::RequestExitWithStatus(false, Good ? 0 : 1);
	}

	void EnableProbe()
	{
		if (!GIsEditor && IsRunningGame() && !IsRunningCommandlet() && FParse::Param(FCommandLine::Get(), TEXT("DreamSkillPulseProbe")))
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
