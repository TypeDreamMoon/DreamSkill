// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillPresentationComponent.h"
#include "Components/AudioComponent.h"
#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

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
					Component = Anchor
						? UNiagaraFunctionLibrary::SpawnSystemAttached(System, Anchor, Cue.Socket,
							FVector::ZeroVector, FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, true)
						: UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, System, Cue.Point);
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
		else if (auto* Fx = Cast<UNiagaraComponent>(Entry.Component.Get())) { Fx->DestroyComponent(); }
	}
}
