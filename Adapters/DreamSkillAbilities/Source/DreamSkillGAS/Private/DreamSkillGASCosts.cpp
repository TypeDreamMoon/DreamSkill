// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillGASCosts.h"

#include "AbilitySystemComponent.h"
#include "DreamSkillBackend.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace UE::DreamSkill::GasCosts
{
	// Skill IDs are identifiers, so this duration parameter cannot collide with a skill key.
	static const FName DurationKey(TEXT("DreamSkill.CooldownSeconds"));
	using FCharges = TMap<FGameplayAttribute, float>;

	static bool Accumulate(const FDreamSkillGASCosts& Costs, const TMap<FName, float>& Prices, FCharges& Charges)
	{
		for (const auto& Price : Prices)
		{
			if (!FMath::IsFinite(Price.Value) || Price.Value < 0.f) { return false; }
			if (Price.Value == 0.f) { continue; }
			const FGameplayAttribute* Attribute = Costs.Attributes.Find(Price.Key);
			const FProperty* Property = Attribute ? Attribute->GetUProperty() : nullptr;
			const UClass* Owner = Property ? Cast<UClass>(Property->GetOwnerStruct()) : nullptr;
			if (!Owner || !Owner->IsChildOf(UAttributeSet::StaticClass()) || !FGameplayAttribute::IsSupportedProperty(Property))
			{
				return false;
			}
			float& Total = Charges.FindOrAdd(*Attribute);
			Total += Price.Value;
			if (!FMath::IsFinite(Total)) { return false; }
		}
		return true;
	}

	static bool Affordable(const UAbilitySystemComponent& ASC, const FCharges& Charges)
	{
		for (const auto& Charge : Charges)
		{
			if (!ASC.HasAttributeSetForAttribute(Charge.Key)) { return false; }
			const float Balance = ASC.GetNumericAttribute(Charge.Key);
			if (!FMath::IsFinite(Balance) || Balance < Charge.Value) { return false; }
		}
		return true;
	}

	static FName Prepare(const FDreamSkillGASCosts& Costs, UAbilitySystemComponent& ASC,
		const FDreamSkillRequest& Request, FCharges& Charges)
	{
		const FDreamSkillAction* Action = Request.Action();
		if (!Action || Request.Definition->SkillId.IsNone()) { return TEXT("InvalidRequest"); }
		if (!Request.bInternal)
		{
			const FDreamSkillDefinition& Skill = *Request.Definition;
			if (Skill.CooldownMs < 0) { return TEXT("InvalidRequest"); }
			// Check earlier versions even if this revision has no cooldown.
			if (Costs.Remaining(ASC, Skill.SkillId) > 0.f) { return TEXT("Cooldown"); }
			if (!Accumulate(Costs, Skill.Cost, Charges)) { return TEXT("Cost"); }
		}
		if (!Accumulate(Costs, Action->Cost, Charges) || !Affordable(ASC, Charges)) { return TEXT("Cost"); }
		return NAME_None;
	}

	static bool Spend(UAbilitySystemComponent& ASC, const FCharges& Charges)
	{
		if (Charges.IsEmpty()) { return true; }

		// One server-only instant effect. Coalescing aliases makes the affordability check
		// and the actual modifier agree even when two resources bind to one attribute.
		TStrongObjectPtr<UGameplayEffect> Payment(NewObject<UGameplayEffect>(GetTransientPackage(), NAME_None, RF_Transient));
		Payment->DurationPolicy = EGameplayEffectDurationType::Instant;
		for (const auto& Charge : Charges)
		{
			FGameplayModifierInfo& Mod = Payment->Modifiers.AddDefaulted_GetRef();
			Mod.Attribute = Charge.Key;
			Mod.ModifierOp = EGameplayModOp::AddBase;
			Mod.ModifierMagnitude = FScalableFloat(-Charge.Value);
		}

		// An instant GE can pass application checks while PreGameplayEffectExecute vetoes
		// individual modifiers. Inspect the executed copy, not the original spec.
		TArray<FGameplayEffectModifiedAttribute> Executed;
		const FDelegateHandle Listener = ASC.OnGameplayEffectAppliedDelegateToSelf.AddLambda(
			[&Executed, Effect = Payment.Get()](UAbilitySystemComponent*, const FGameplayEffectSpec& Applied, FActiveGameplayEffectHandle)
			{
				if (Applied.Def == Effect) { Executed = Applied.ModifiedAttributes; }
			});
		const FGameplayEffectSpec Spec(Payment.Get(), ASC.MakeEffectContext(), 1.f);
		const FActiveGameplayEffectHandle Handle = ASC.ApplyGameplayEffectSpecToSelf(Spec);
		ASC.OnGameplayEffectAppliedDelegateToSelf.Remove(Listener);

		bool bPaid = Handle.WasSuccessfullyApplied() && Executed.Num() == Charges.Num();
		for (const FGameplayEffectModifiedAttribute& Change : Executed)
		{
			const float* Price = Charges.Find(Change.Attribute);
			bPaid &= Price && Change.TotalMagnitude == -*Price;
		}
		if (!bPaid)
		{
			// Undo only this effect's additive changes, preserving unrelated callback edits.
			for (const FGameplayEffectModifiedAttribute& Change : Executed)
			{
				if (ASC.HasAttributeSetForAttribute(Change.Attribute))
				{
					ASC.ApplyModToAttribute(Change.Attribute, EGameplayModOp::AddBase, -Change.TotalMagnitude);
				}
			}
		}
		return bPaid;
	}
}

UDreamSkillCooldownEffect::UDreamSkillCooldownEffect(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	DurationPolicy = EGameplayEffectDurationType::HasDuration;
	FSetByCallerFloat Seconds;
	Seconds.DataName = UE::DreamSkill::GasCosts::DurationKey;
	DurationMagnitude = FGameplayEffectModifierMagnitude(Seconds);
}

float FDreamSkillGASCosts::Remaining(UAbilitySystemComponent& ASC, FName SkillId) const
{
	if (SkillId.IsNone() || !ASC.GetWorld()) { return 0.f; }
	FGameplayEffectQuery Query;
	Query.EffectDefinition = UDreamSkillCooldownEffect::StaticClass();
	Query.CustomMatchDelegate.BindLambda([SkillId](const FActiveGameplayEffect& Effect)
	{
		return Effect.Spec.GetSetByCallerMagnitude(SkillId, false) > 0.f;
	});
	float Seconds = 0.f;
	for (float Time : ASC.GetActiveEffectsTimeRemaining(Query)) { Seconds = FMath::Max(Seconds, Time); }
	return Seconds;
}

FName FDreamSkillGASCosts::Check(UAbilitySystemComponent& ASC, const FDreamSkillRequest& Request) const
{
	UE::DreamSkill::GasCosts::FCharges Charges;
	return UE::DreamSkill::GasCosts::Prepare(*this, ASC, Request, Charges);
}

FName FDreamSkillGASCosts::Commit(UAbilitySystemComponent& ASC, const FDreamSkillRequest& Request) const
{
	using namespace UE::DreamSkill::GasCosts;
	check(IsInGameThread());
	if (!ASC.IsOwnerActorAuthoritative()) { return TEXT("Authority"); }

	// GAS can call gameplay code synchronously. Serialize only this ASC, even across backend instances.
	static TSet<const UAbilitySystemComponent*> InFlight;
	if (InFlight.Contains(&ASC)) { return TEXT("Busy"); }
	InFlight.Add(&ASC);
	ON_SCOPE_EXIT { InFlight.Remove(&ASC); };

	FCharges Charges;
	const FName Failure = Prepare(*this, ASC, Request, Charges);
	if (!Failure.IsNone()) { return Failure; }
	FActiveGameplayEffectHandle Cooldown;
	if (!Request.bInternal && Request.Definition->CooldownMs > 0)
	{
		if (!ASC.GetWorld()) { return TEXT("Cooldown"); }
		FGameplayEffectSpec Spec(GetDefault<UDreamSkillCooldownEffect>(), ASC.MakeEffectContext(), 1.f);
		Spec.SetSetByCallerMagnitude(DurationKey, Request.Definition->CooldownMs / 1000.f);
		Spec.SetSetByCallerMagnitude(Request.Definition->SkillId, 1.f);
		Cooldown = ASC.ApplyGameplayEffectSpecToSelf(Spec);
		if (!Cooldown.IsValid() || !ASC.GetActiveGameplayEffect(Cooldown)) { return TEXT("Cooldown"); }
	}

	// A cooldown callback may have spent resources. Never charge against the stale balance.
	if ((Cooldown.IsValid() && !Affordable(ASC, Charges)) || !Spend(ASC, Charges))
	{
		if (Cooldown.IsValid()) { ASC.RemoveActiveGameplayEffect(Cooldown); }
		return TEXT("Cost");
	}
	return NAME_None;
}
