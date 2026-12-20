// Copyright DreamMoon. All Rights Reserved.

#include "DskGasFixture.h"
#include "DreamSkillComponent.h"
#include "DreamSkillGASBackend.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Costs
{
	static FDreamSkillRequest MakeRequest(FName Id, int32 CooldownMs)
	{
		auto Definition = MakeShared<FDreamSkillDefinition>();
		Definition->SkillId = Id;
		Definition->CooldownMs = CooldownMs;
		Definition->Cost.Add(TEXT("Stamina"), 12.f);
		auto& Action = Definition->Actions.AddDefaulted_GetRef();
		Action.Id = TEXT("First");
		Action.Cost.Add(TEXT("Effort"), 8.f);
		FDreamSkillRequest Request;
		Request.RequestId = FGuid::NewGuid();
		Request.Handle.ActionId = Action.Id;
		Request.Definition = Definition;
		return Request;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskCostAggregation, "DreamSkill.GAS.Costs.Aggregation",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskCostAggregation::RunTest(const FString& Parameters)
	{
		FDskGasFixture Fixture;
		if (!Fixture.Open(*this)) { return false; }
		auto& ASC = *Fixture.ASC;
		auto& Stats = *Fixture.Attributes;
		FDreamSkillGASCosts Costs = Fixture.MakeBackend()->Costs;
		auto Request = MakeRequest(TEXT("Slash"), 1000);
		Stats.SetStamina(19.f);
		TestTrue(TEXT("Missing action resource binding rejects the whole request"), Costs.Commit(ASC, Request) == TEXT("Cost"));
		Costs.Attributes.Add(TEXT("Effort"), UDskGasAttributes::GetStaminaAttribute());
		TestTrue(TEXT("Two aliases must fit together"), Costs.Check(ASC, Request) == TEXT("Cost") && Costs.Commit(ASC, Request) == TEXT("Cost"));
		TestTrue(TEXT("No fee or cooldown after rejection"), Stats.GetStamina() == 19.f && Costs.Remaining(ASC, TEXT("Slash")) == 0.f);

		Stats.SetStamina(28.f);
		TestTrue(TEXT("Query is side-effect free"), Costs.Check(ASC, Request).IsNone() && Stats.GetStamina() == 28.f
			&& Costs.Remaining(ASC, TEXT("Slash")) == 0.f);
		int32 Changes = 0;
		FName Nested;
		FDreamSkillGASCosts Other = Costs;
		const auto Listener = ASC.GetGameplayAttributeValueChangeDelegate(UDskGasAttributes::GetStaminaAttribute()).AddLambda(
			[&](const FOnAttributeChangeData&)
			{
				if (++Changes == 1)
				{
					Nested = Other.Commit(ASC, MakeRequest(TEXT("Other"), 0));
				}
			});
		const FName Result = Costs.Commit(ASC, Request);
		ASC.GetGameplayAttributeValueChangeDelegate(UDskGasAttributes::GetStaminaAttribute()).Remove(Listener);
		TestTrue(TEXT("One GE modifier charges both aliases"), Result.IsNone() && Changes == 1 && Stats.GetStamina() == 8.f);
		TestTrue(TEXT("Reject synchronous reentry even through another adapter"), Nested == TEXT("Busy"));

		Request.bInternal = true;
		Request.RequestId = FGuid::NewGuid();
		TestTrue(TEXT("Internal re-entry ignores skill cost and cooldown"), Costs.Check(ASC, Request).IsNone()
			&& Costs.Commit(ASC, Request).IsNone() && Stats.GetStamina() == 0.f);
		TestTrue(TEXT("Internal cost still requires funds"), Costs.Check(ASC, Request) == TEXT("Cost"));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskCostRefusal, "DreamSkill.GAS.Costs.Refusal",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskCostRefusal::RunTest(const FString& Parameters)
	{
		FDskGasFixture Fixture;
		if (!Fixture.Open(*this)) { return false; }
		auto& ASC = *Fixture.ASC;
		FDreamSkillGASCosts Costs = Fixture.MakeBackend()->Costs;
		Costs.Attributes.Add(TEXT("Effort"), UDskGasAttributes::GetManaAttribute());
		const auto Request = MakeRequest(TEXT("Cast"), 2000);
		int32 Blocked = 0;
		const int32 Rule = ASC.GameplayEffectApplicationQueries.Add(FGameplayEffectApplicationQuery::CreateLambda(
			[&Blocked](const FActiveGameplayEffectsContainer&, const FGameplayEffectSpec& Spec)
			{
				if (Spec.Def->DurationPolicy != EGameplayEffectDurationType::Instant) { return true; }
				++Blocked;
				return false;
			}));
		const FName Rejected = Costs.Commit(ASC, Request);
		ASC.GameplayEffectApplicationQueries.RemoveAt(Rule);
		TestTrue(TEXT("GAS blocked a single multi-resource payment"), Blocked == 1 && Rejected == TEXT("Cost"));
		TestTrue(TEXT("Both resources untouched"), Fixture.Attributes->GetStamina() == 100.f && Fixture.Attributes->GetMana() == 100.f);
		TestTrue(TEXT("Provisional cooldown rolled back"), Costs.Remaining(ASC, TEXT("Cast")) == 0.f && Costs.Check(ASC, Request).IsNone());

		const auto Drain = ASC.OnActiveGameplayEffectAddedDelegateToSelf.AddLambda(
			[&Fixture](UAbilitySystemComponent*, const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle)
			{
				if (Spec.Def == GetDefault<UDreamSkillCooldownEffect>()) { Fixture.Attributes->SetMana(0.f); }
			});
		const FName Race = Costs.Commit(ASC, Request);
		ASC.OnActiveGameplayEffectAddedDelegateToSelf.Remove(Drain);
		TestTrue(TEXT("Recheck after synchronous drain"), Race == TEXT("Cost") && Fixture.Attributes->GetStamina() == 100.f
			&& Fixture.Attributes->GetMana() == 0.f && Costs.Remaining(ASC, TEXT("Cast")) == 0.f);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskCostCooldown, "DreamSkill.GAS.Costs.Cooldown",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskCostCooldown::RunTest(const FString& Parameters)
	{
		FDskGasFixture Fixture;
		if (!Fixture.Open(*this) || !Fixture.BeginPlay()) { return false; }
		auto& ASC = *Fixture.ASC;
		auto* Host = NewObject<UDreamSkillComponent>(Fixture.Fighter);
		Host->RegisterComponent();
		ON_SCOPE_EXIT { Host->Unequip(); };
		TStrongObjectPtr<UDreamSkillSet> Set(NewObject<UDreamSkillSet>());
		Set->SetId = TEXT("TestHero");
		Set->Backend = TEXT("GAS");
		auto* Skill = NewObject<UDreamSkillAsset>(Set.Get());
		Skill->Definition.SkillId = TEXT("Pulse");
		Skill->Definition.Entry = TEXT("Burst");
		Skill->Definition.Ability = TEXT("GA_DreamSkill");
		Skill->Definition.CooldownMs = 100;
		auto& Entry = Skill->Definition.Actions.AddDefaulted_GetRef();
		Entry.Id = TEXT("Burst");
		Entry.bInstant = true;
		Set->Skills.Add(TEXT("OldSlot"), Skill);
		FString Error;
		auto* First = Fixture.MakeBackend();
		if (!Host->Equip(Set.Get(), First, Error)) { AddError(Error); return false; }
		if (!TestTrue(TEXT("Start instant skill"), Host->Request(TEXT("OldSlot")).Committed())) { return false; }
		TestEqual(TEXT("Cooldown in seconds"), First->Costs.Remaining(ASC, TEXT("Pulse")), 0.1f, 0.001f);

		Host->Unequip();
		Set->Skills.Remove(TEXT("OldSlot"));
		Set->Skills.Add(TEXT("NewSlot"), Skill);
		++Skill->Definition.Version;
		Skill->Definition.CooldownMs = 0;
		auto* Second = Fixture.MakeBackend();
		if (!Host->Equip(Set.Get(), Second, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Re-equip cannot bypass an old cooldown"), Host->Query(TEXT("NewSlot")) == TEXT("Cooldown")
			&& !Host->Request(TEXT("NewSlot")).Committed());

		Second->Costs.Attributes.Add(TEXT("Effort"), UDskGasAttributes::GetManaAttribute());
		TestTrue(TEXT("Distinct skill can pay and start its own cooldown"), Second->Costs.Commit(ASC, MakeRequest(TEXT("Other"), 1000)).IsNone());
		FGameplayEffectQuery Active;
		Active.EffectDefinition = UDreamSkillCooldownEffect::StaticClass();
		TestEqual(TEXT("Two live duration effects"), ASC.GetActiveEffects(Active).Num(), 2);
		for (int32 Frame = 0; Frame < 10; ++Frame)
		{
			if (!Fixture.Tick(0.02f)) { AddError(TEXT("Could not tick GAS test world.")); return false; }
		}
		TestTrue(TEXT("Only the short GE expired"), ASC.GetActiveEffects(Active).Num() == 1
			&& Second->Costs.Remaining(ASC, TEXT("Pulse")) == 0.f && Second->Costs.Remaining(ASC, TEXT("Other")) > 0.f);
		TestTrue(TEXT("Re-equipped skill is usable after expiry"), Host->Query(TEXT("NewSlot")).IsNone()
			&& Host->Request(TEXT("NewSlot")).Committed());
		return !HasAnyErrors();
	}
}
#endif
