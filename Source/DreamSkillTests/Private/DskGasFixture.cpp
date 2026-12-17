// Copyright DreamMoon. All Rights Reserved.

#include "DskGasFixture.h"

#include "DreamSkillGASBackend.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "NativeGameplayTags.h"
#include "Tests/AutomationCommon.h"

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_DskExclusiveAbility, "DreamSkill.Tests.ExclusiveAbility");

UDskExclusiveAbility::UDskExclusiveAbility()
{
	BlockAbilitiesWithTag.AddTag(TAG_DskExclusiveAbility.GetTag());
	SetAssetTags(BlockAbilitiesWithTag);
}

ADskGasFighter::ADskGasFighter()
{
	ASC = CreateDefaultSubobject<UAbilitySystemComponent>(TEXT("Abilities"));
	Attributes = CreateDefaultSubobject<UDskGasAttributes>(TEXT("Resources"));
}

FDskGasFixture::FDskGasFixture() = default;
FDskGasFixture::~FDskGasFixture() = default;

UWorld* FDskGasFixture::GetWorld() const
{
	return World ? World->GetTestWorld() : nullptr;
}

bool FDskGasFixture::Open(FAutomationTestBase& Test)
{
	if (!Test.TestFalse(TEXT("One world per GAS fixture"), World.IsValid())) { return false; }
	World = MakeUnique<FTestWorldWrapper>();
	if (!Test.TestTrue(TEXT("Create GAS test world"), World->CreateTestWorld(EWorldType::Game))) { return false; }
	Fighter = GetWorld()->SpawnActor<ADskGasFighter>();
	if (!Test.TestNotNull(TEXT("Spawn GAS fighter"), Fighter)) { return false; }
	ASC = Fighter->GetAbilitySystemComponent();
	Attributes = Fighter->Attributes;
	ASC->AddAttributeSetSubobject(Attributes);
	ASC->InitAbilityActorInfo(Fighter, Fighter);
	return Test.TestTrue(TEXT("ASC uses fighter's resource set"), ASC->GetSet<UDskGasAttributes>() == Attributes);
}

UDreamSkillGASBackend* FDskGasFixture::MakeBackend() const
{
	if (!IsValid(Fighter)) { return nullptr; }
	auto* Backend = NewObject<UDreamSkillGASBackend>(Fighter);
	Backend->Costs.Attributes.Add(TEXT("Stamina"), UDskGasAttributes::GetStaminaAttribute());
	Backend->Costs.Attributes.Add(TEXT("Mana"), UDskGasAttributes::GetManaAttribute());
	Backend->Costs.Attributes.Add(TEXT("Energy"), UDskGasAttributes::GetEnergyAttribute());
	Backend->Costs.Attributes.Add(TEXT("Ammo"), UDskGasAttributes::GetAmmoAttribute());
	return Backend;
}
