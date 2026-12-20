// Copyright DreamMoon. All Rights Reserved.

#include "Modules/ModuleManager.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Animation/AnimInstance.h"
#include "DreamSkillAbilityMontage.h"
#include "DreamSkillBackendRegistry.h"
#include "DreamSkillComponent.h"
#include "DreamSkillGASBackend.h"

class FDreamSkillGASModule final : public IModuleInterface, public IDreamSkillAbilityMontage
{
public:
	virtual void StartupModule() override
	{
		FString Error;
		Registration = FDreamSkillBackendRegistry::Register(TEXT("GAS"),
			[](UDreamSkillComponent& Host, const UDreamSkillSet&, FString&) -> UDreamSkillBackend*
			{
				return NewObject<UDreamSkillGASBackend>(&Host);
			}, Error);
		if (!Registration.IsValid())
		{
			UE_LOG(LogTemp, Error, TEXT("DreamSkill GAS registration failed: %s"), *Error);
			return;
		}
		IModularFeatures::Get().RegisterModularFeature(FeatureName(), this);
	}

	virtual void ShutdownModule() override
	{
		if (!Registration.IsValid()) { return; }
		// Retire equipped hosts while their master montages can still use the ASC.
		ensure(FDreamSkillBackendRegistry::Unregister(Registration));
		IModularFeatures::Get().UnregisterModularFeature(FeatureName(), this);
	}

	virtual bool Resolve(UDreamSkillBackend& Backend, AActor* Actor, FName Slot,
		UAbilitySystemComponent*& ASC, UGameplayAbility*& Ability) const override
	{
		auto* GAS = Cast<UDreamSkillGASBackend>(&Backend);
		ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Actor);
		const auto* Spec = GAS && ASC ? ASC->FindAbilitySpecFromHandle(GAS->FindSpec(Slot)) : nullptr;
		Ability = Spec && Spec->IsActive() ? Spec->GetPrimaryInstance() : nullptr;
		return Ability != nullptr;
	}

	virtual bool Bind(UAnimInstance* Anim, UAbilitySystemComponent* ASC, UGameplayAbility* Ability,
		FDreamSkillAbilityOwner& Out) const override
	{
		if (!IsValid(Anim) || !IsValid(ASC) || !IsValid(Ability) || !Ability->IsInstantiated() || !Ability->IsActive() ||
			Ability->GetAbilitySystemComponentFromActorInfo() != ASC || !ASC->AbilityActorInfo.IsValid() ||
			ASC->AbilityActorInfo->GetAnimInstance() != Anim) { return false; }
		Out.Component = ASC;
		Out.Ability = Ability;
		return true;
	}

	virtual float Play(const FDreamSkillAbilityOwner& Owner, UAnimMontage* Asset, float Rate, float Position) const override
	{
		auto* ASC = Cast<UAbilitySystemComponent>(Owner.Component.Get());
		auto* Ability = Cast<UGameplayAbility>(Owner.Ability.Get());
		return ASC && Ability ? ASC->PlayMontage(Ability, Ability->GetCurrentActivationInfo(), Asset, Rate, NAME_None, Position) : 0.f;
	}

	virtual bool Stop(const FDreamSkillAbilityOwner& Owner, UAnimInstance* Anim, UAnimMontage* Asset) const override
	{
		auto* ASC = Cast<UAbilitySystemComponent>(Owner.Component.Get());
		auto* Ability = Cast<UGameplayAbility>(Owner.Ability.Get());
		if (!ASC || !Ability || !ASC->AbilityActorInfo.IsValid() || ASC->AbilityActorInfo->GetAnimInstance() != Anim ||
			ASC->GetCurrentMontage() != Asset || ASC->GetAnimatingAbility() != Ability) { return false; }
		ASC->CurrentMontageStop(0.f);
		if (Owner.Component.IsValid() && Owner.Ability.IsValid() && !ASC->GetCurrentMontage()) { ASC->ClearAnimatingAbility(Ability); }
		return true;
	}

private:
	FDreamSkillBackendRegistration Registration;
};

IMPLEMENT_MODULE(FDreamSkillGASModule, DreamSkillGAS)
