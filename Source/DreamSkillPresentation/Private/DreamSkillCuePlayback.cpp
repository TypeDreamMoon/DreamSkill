// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillPresentationComponent.h"
#include "Components/AudioComponent.h"
#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "DskParticleProfile.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

namespace UE::DreamSkill::CuePool
{
	// A timeline can interrupt a cue after the emitter has completed. Use ManualRelease
	// so a stale Held entry cannot stop somebody else's recycled component.
	static UNiagaraComponent* Spawn(const UObject* WorldContext, UNiagaraSystem* System, USceneComponent* Anchor,
		FName Socket, const FVector& Point)
	{
		auto* FX = Anchor
			? UNiagaraFunctionLibrary::SpawnSystemAttached(System, Anchor, Socket, FVector::ZeroVector, FRotator::ZeroRotator,
				EAttachLocation::KeepRelativeOffset, false, true, ENCPoolMethod::ManualRelease)
			: UNiagaraFunctionLibrary::SpawnSystemAtLocation(WorldContext, System, Point, FRotator::ZeroRotator,
				FVector::OneVector, false, true, ENCPoolMethod::ManualRelease);
		Particles::Observe(FX);
		return FX;
	}

	static void Return(UNiagaraComponent* FX)
	{
		Particles::Release(FX);
		if (FX->PoolingMethod != ENCPoolMethod::ManualRelease) { return; }
		// Activate can defer a not-yet-ready renderer/PSO. Niagara's regular
		// deactivation clears that queued activation; DeactivateImmediate alone
		// may leave it armed for the next owner of this pooled component.
		if (!FX->IsActive()) { FX->Deactivate(); }
		if (!IsValid(FX) || FX->PoolingMethod != ENCPoolMethod::ManualRelease) { return; }
		FX->DeactivateImmediate();
		if (IsValid(FX) && FX->GetWorld() && FX->PoolingMethod == ENCPoolMethod::ManualRelease) { FX->ReleaseToPool(); }
	}
}

void UDreamSkillPresentationComponent::Emit(const FDreamSkillFeedback& Cue, USceneComponent* Anchor,
	bool bPersistent, int32 UntilMs)
{
	if (bSuppressed || Cue.Handle != Current || Delivered.Contains(Cue.EventId)) { return; }
	Delivered.Add(Cue.EventId);
	if (bPlayNative && Cue.Kind != EDreamSkillCue::HitStop && Cue.Kind != EDreamSkillCue::StopFX && Cue.Kind != EDreamSkillCue::StopSound)
	{
		UObject* Asset = ResolveCueAsset(Cue.Asset);
		if (!IsValid(Asset)) { ++Missing; }
		else if (GetOwner() && GetOwner()->GetNetMode() != NM_DedicatedServer)
		{
			UActorComponent* Component = nullptr;
			if (Cue.Kind == EDreamSkillCue::SpawnFX && !bPersistent)
			{
				if (auto* System = Cast<UNiagaraSystem>(Asset))
				{
					Component = UE::DreamSkill::CuePool::Spawn(this, System, Anchor, Cue.Socket, Cue.Point);
				}
			}
			else if (Cue.Kind == EDreamSkillCue::Sound && UntilMs != INDEX_NONE)
			{
				if (auto* Sound = Cast<USoundBase>(Asset))
				{
					Component = UGameplayStatics::SpawnSoundAtLocation(this, Sound, Cue.Point, FRotator::ZeroRotator, Cue.Amount);
				}
			}
			else { FDreamSkillFeedbackSink::Play(GetOwner(), Cue, Asset); }
			if (IsValid(Component)) { Held.Add({Component, Cue.Kind, Cue.EventId, UntilMs}); }
		}
	}
	OnCue.Broadcast(Cue);
}

void UDreamSkillPresentationComponent::Release(int32 LocalMs, bool bStopFX)
{
	TArray<FResource> Due;
	for (int32 I = Held.Num() - 1; I >= 0; --I)
	{
		const auto& Entry = Held[I];
		if (!Entry.Component.IsValid() || LocalMs == MAX_int32 || (bStopFX && Entry.Kind == EDreamSkillCue::SpawnFX) ||
			(Entry.UntilMs != INDEX_NONE && Entry.UntilMs <= LocalMs))
		{
			Due.Add(Entry);
			Held.RemoveAtSwap(I, 1, EAllowShrinking::No);
		}
	}
	for (const auto& Entry : Due)
	{
		if (auto* Audio = Cast<UAudioComponent>(Entry.Component.Get())) { Audio->Stop(); }
		else if (auto* Fx = Cast<UNiagaraComponent>(Entry.Component.Get())) { UE::DreamSkill::CuePool::Return(Fx); }
	}
}

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponentPool.h"
#include "Tests/AutomationCommon.h"

namespace UE::DreamSkill::CuePool
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskPooledCueReuse, "DreamSkill.Resources.NiagaraReuse",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

	bool FDskPooledCueReuse::RunTest(const FString&)
	{
		FTestWorldWrapper Fixture;
		if (!Fixture.CreateTestWorld(EWorldType::Game) || !Fixture.BeginPlayInTestWorld())
		{
			Fixture.ForwardErrorMessages(this);
			return false;
		}
		auto* World = Fixture.GetTestWorld();
		auto* System = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Systems/RadialBurst.RadialBurst"));
		auto* Actor = World->SpawnActor<AActor>();
		if (!TestTrue(TEXT("Test actor and installed template"), Actor && System)) { return false; }
		// In editor an on-demand compile invalidates the system's existing component
		// pools. Complete it before checkout so first use measures reclamation in a
		// stable pool. There is no wait in the runtime playback path.
		System->WaitForCompilationComplete(true, false);
		if (!TestFalse(TEXT("Template ready before checking out the first effect"),
			System->HasOutstandingCompilationRequests(true))) { return false; }
		auto* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root);
		Root->RegisterComponent();
		const bool bCanReuse = UNiagaraComponentPool::Enabled() && System->MaxPoolSize != 0;
		auto* Attached = Spawn(World, System, Root, NAME_None, {});
		if (!TestTrue(TEXT("Attached timeline cue held until explicitly released"), IsValid(Attached) &&
			Attached->PoolingMethod == ENCPoolMethod::ManualRelease && Attached->GetAttachParent() == Root)) { return false; }
		TWeakObjectPtr<UNiagaraComponent> Original(Attached);
		Return(Attached);
		if (bCanReuse)
		{
			if (!TestTrue(TEXT("Released component is still owned by the world pool"), Original.IsValid())) { return false; }
			TestTrue(TEXT("Ready for reuse in the same pool"), Original->PoolingMethod == ENCPoolMethod::FreeInPool);
			TestFalse(TEXT("Detached from its original owner"), Original->GetAttachParent() != nullptr);
			TestFalse(TEXT("Inactive after manual return"), Original->IsActive());
			TestTrue(TEXT("Hidden or unregistered while in the pool"), !Original->IsRegistered() || !Original->IsVisible());
		}
		const FVector Point(245, 10, 93);
		auto* Reused = Spawn(World, System, nullptr, NAME_None, Point);
		if (!TestNotNull(TEXT("Cue can be spawned again"), Reused)) { return false; }
		TestTrue(TEXT("A new cue has a fresh origin and no stale socket"),
			Reused->GetComponentLocation().Equals(Point) && !Reused->GetAttachParent());
		if (bCanReuse) { TestTrue(TEXT("Reused the same component"), Reused == Original.Get()); }
		auto* Concurrent = Spawn(World, System, Root, NAME_None, {});
		TestTrue(TEXT("Concurrent cue receives a different component"), IsValid(Concurrent) && Concurrent != Reused);
		if (IsValid(Reused)) { Return(Reused); }
		if (bCanReuse)
		{
			TestTrue(TEXT("Second return relinquishes component ownership"), Original.IsValid() &&
				Original->PoolingMethod == ENCPoolMethod::FreeInPool && !Original->IsActive());
		}
		// Even a pool with room for just one component retains the first return.
		if (IsValid(Concurrent)) { Return(Concurrent); }
		AddInfo(FString::Printf(TEXT("Niagara pool enabled=%d max=%u sameInstance=%d"),
			int32(UNiagaraComponentPool::Enabled()), System->MaxPoolSize, int32(Original.IsValid() && Reused == Original.Get())));
		return !HasAnyErrors();
	}
}
#endif
