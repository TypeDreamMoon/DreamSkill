// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSceneFX.h"

#include "Components/PointLightComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Scene.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "NiagaraComponent.h"
#include "DskParticleProfile.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"

namespace UE::DreamSkill::SceneFX
{
	USceneComponent* Resolve(AActor& Actor, FName& Socket)
	{
		if (Socket.IsNone()) { return Actor.GetRootComponent(); }

		// DreamRealm copies the weapon mesh and its skeletal attachment, but not component names.
		UStaticMeshComponent* Weapon = nullptr;
		bool bAmbiguous = false;
		for (UActorComponent* Part : Actor.GetComponents())
		{
			auto* Scene = Cast<USceneComponent>(Part);
			if (!IsValid(Scene) || !Scene->IsRegistered()) { continue; }
			if (Scene->DoesSocketExist(Socket)) { return Scene; }
			auto* Mesh = Cast<UStaticMeshComponent>(Scene);
			auto* Body = Mesh ? Cast<USkinnedMeshComponent>(Mesh->GetAttachParent()) : nullptr;
			if (Socket == TEXT("Weapon") && IsValid(Body) && Body->IsRegistered() && Mesh->GetStaticMesh() &&
				!Mesh->GetAttachSocketName().IsNone() && Body->DoesSocketExist(Mesh->GetAttachSocketName()))
			{
				bAmbiguous |= Weapon != nullptr;
				Weapon = Mesh;
			}
		}
		Socket = NAME_None;
		return bAmbiguous ? nullptr : Weapon;
	}

	void SampleLight(UPointLightComponent& Light, const FDreamSkillEffect& Effect, float Weight)
	{
		FVector Offset = Effect.Offset;
		if (auto* Spot = Cast<USpotLightComponent>(&Light))
		{
			const bool bRim = Effect.Parameter == TEXT("Rim");
			if (bRim && Offset.IsNearlyZero()) { Offset = FVector(-130, 65, 100); }
			Spot->SetOuterConeAngle(bRim ? 36.f : 52.f);
			Spot->SetInnerConeAngle(bRim ? 18.f : 26.f);
			Spot->SetRelativeRotation(Offset.IsNearlyZero() ? FRotator::ZeroRotator : (-Offset).Rotation());
		}
		Light.SetRelativeLocation(Offset);
		Light.SetLightColor(Effect.Color);
		Light.SetAttenuationRadius(Effect.Radius);
		Light.SetIntensity(Effect.Strength * Weight);
	}

	void SampleParticles(UNiagaraComponent& FX, const FDreamSkillEffect& Effect, int32 TimeMs, float Weight)
	{
		// Standard Niagara assets, including compiled DreamFX systems, can opt into these user parameters.
		const auto& Params = FX.GetAsset()->GetExposedParameters();
		const FName Strength = Effect.Parameter.IsNone() ? FName(TEXT("User.Strength")) : Effect.Parameter;
		const bool bStrength = Params.IndexOf(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), Strength)) != INDEX_NONE;
		if (bStrength) { FX.SetVariableFloat(Strength, Weight * Effect.Strength); }
		if (Params.IndexOf(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Radius"))) != INDEX_NONE)
		{
			FX.SetVariableFloat(TEXT("User.Radius"), Effect.Radius);
		}
		if (Params.IndexOf(FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), TEXT("User.Color"))) != INDEX_NONE)
		{
			FX.SetVariableLinearColor(TEXT("User.Color"), Effect.Color);
		}
		// Templates without a strength input can still fade their local scale. World-space ribbons
		// retain their recorded path and need a bound strength input for true opacity control.
		FX.SetRelativeLocation(Effect.Offset);
		FX.SetRelativeScale3D(FVector(bStrength ? 1.f : FMath::Max(Weight, 0.001f)));
		FX.SetVisibility(Weight > 0.f && Effect.Strength > 0.f);
		FX.UpdateComponentToWorld();

		const float Age = (TimeMs - Effect.StartMs) * 0.001f * Effect.Rate;
		if (!FX.IsRegistered())
		{
			FX.RegisterComponent();
			if (FX.IsRegistered() && FApp::CanEverRender()) { FX.Activate(true); }
		}
		else if (Age < FX.GetDesiredAge() && FX.IsComplete() && FApp::CanEverRender())
		{
			FX.Activate(true);
		}
		FX.SetDesiredAge(Age);
		// Also services deferred activation. Solo simulation owns its clock even in a ticking game world.
		if (FX.IsRegistered() && FApp::CanEverRender()) { FX.TickComponent(0.f, LEVELTICK_All, nullptr); }
		FX.SetComponentTickEnabled(false);
	}
}

FDreamSkillSceneFX::~FDreamSkillSceneFX()
{
	Stop();
}

void FDreamSkillSceneFX::Apply(AActor* Actor, const TArray<FDreamSkillEffect>& Effects, int32 TimeMs,
	const TMap<FName, TObjectPtr<UObject>>& Assets)
{
	using namespace UE::DreamSkill::SceneFX;
	UWorld* World = IsValid(Actor) ? Actor->GetWorld() : nullptr;
	if (!IsValid(World) || World->bIsTearingDown || Actor->IsActorBeingDestroyed() || World->GetNetMode() == NM_DedicatedServer)
	{
		Stop();
		return;
	}

	TSet<FName> Sampled;
	for (const FDreamSkillEffect& Effect : Effects)
	{
		const bool bLight = Effect.Kind == EDreamSkillEffectKind::Light;
		if ((!bLight && Effect.Kind != EDreamSkillEffectKind::Niagara) || Effect.Id.IsNone() || Sampled.Contains(Effect.Id) ||
			Effect.StartMs < 0 || TimeMs < Effect.StartMs || TimeMs >= Effect.EndMs) { continue; }
		UNiagaraSystem* System = nullptr;
		if (!bLight)
		{
			System = Cast<UNiagaraSystem>(Assets.FindRef(Effect.Asset).Get());
			if (!IsValid(System) || System->GetWarmupTickCount() > 300 ||
				(System->HasFixedTickDelta() && !(System->GetFixedTickDeltaTime() >= 0.001f))) { continue; }
		}
		FName Socket = Effect.Socket;
		USceneComponent* Parent = Resolve(*Actor, Socket);
		if (!IsValid(Parent) || !Parent->IsRegistered() || Parent->GetWorld() != World) { continue; }

		const bool bSpot = Effect.Parameter == TEXT("Spot") || Effect.Parameter == TEXT("Rim");
		UClass* LightClass = bSpot ? USpotLightComponent::StaticClass() : UPointLightComponent::StaticClass();
		auto& Entry = Active.FindOrAdd(Effect.Id);
		USceneComponent* Current = Entry.Get();
		auto* FX = Cast<UNiagaraComponent>(Current);
		if (Current && (!Current->IsRegistered() || Current->GetAttachParent() != Parent || Current->GetAttachSocketName() != Socket ||
			(bLight ? Current->GetClass() != LightClass : !FX || FX->GetAsset() != System)))
		{
			Current->DestroyComponent();
			Current = nullptr;
		}

		const float Weight = Effect.Weight(TimeMs);
		if (bLight)
		{
			auto* Light = Cast<UPointLightComponent>(Current);
			if (!Light)
			{
				Light = NewObject<UPointLightComponent>(Actor, LightClass, NAME_None, RF_Transient);
				Entry = Light;
				Light->SetMobility(EComponentMobility::Movable);
				Light->SetCastShadows(false);
				Light->SetIntensityUnits(ELightUnits::Candelas);
				Light->SetupAttachment(Parent, Socket);
			}
			SampleLight(*Light, Effect, Weight);
			if (!Light->IsRegistered()) { Light->RegisterComponent(); }
		}
		else
		{
			if (!Current)
			{
				FX = NewObject<UNiagaraComponent>(Actor, NAME_None, RF_Transient);
				Entry = FX;
				FX->SetAutoActivate(false);
				FX->SetAutoDestroy(false);
				FX->SetAllowScalability(false);
				FX->SetForceSolo(true);
				FX->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
				FX->SetSeekDelta(1.f / 60.f);
				FX->SetLockDesiredAgeDeltaTimeToSeekDelta(false);
				FX->SetCanRenderWhileSeeking(true);
				FX->SetMaxSimTime(0.001f);
				FX->SetAsset(System);
				// Weapon meshes can be stretched to fit the grip. Preserve the system's authored size.
				FX->SetAbsolute(false, false, true);
				FX->SetupAttachment(Parent, Socket);
			}
			UE::DreamSkill::Particles::Observe(FX);
			SampleParticles(*FX, Effect, TimeMs, Weight);
		}
		if (Entry.IsValid() && Entry->IsRegistered()) { Sampled.Add(Effect.Id); }
	}
	for (auto It = Active.CreateIterator(); It; ++It)
	{
		if (Sampled.Contains(It.Key())) { continue; }
		if (auto* Component = It.Value().Get()) { Component->DestroyComponent(); }
		It.RemoveCurrent();
	}
}

void FDreamSkillSceneFX::Stop()
{
	for (auto& Pair : Active)
	{
		if (auto* Component = Pair.Value.Get()) { Component->DestroyComponent(); }
	}
	Active.Reset();
}

int32 FDreamSkillSceneFX::Num() const
{
	return Lights() + Particles();
}

int32 FDreamSkillSceneFX::Lights() const
{
	int32 Count = 0;
	for (const auto& Pair : Active)
	{
		auto* Light = Cast<UPointLightComponent>(Pair.Value.Get());
		if (Light && Light->IsRegistered()) { ++Count; }
	}
	return Count;
}

int32 FDreamSkillSceneFX::Particles() const
{
	int32 Count = 0;
	for (const auto& Pair : Active)
	{
		auto* FX = Cast<UNiagaraComponent>(Pair.Value.Get());
		if (FX && FX->IsRegistered()) { ++Count; }
	}
	return Count;
}
