// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "AttributeSet.h"
#include "DreamSkillExclusiveAbility.h"
#include "GameFramework/Actor.h"
#include "DskGasFixture.generated.h"

class FAutomationTestBase;
class UDreamSkillGASBackend;
struct FTestWorldWrapper;

UCLASS()
class DREAMSKILLGASTESTS_API UDskGasAttributes : public UAttributeSet
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FGameplayAttributeData Stamina = FGameplayAttributeData(100.f);
	ATTRIBUTE_ACCESSORS_BASIC(UDskGasAttributes, Stamina)

	UPROPERTY()
	FGameplayAttributeData Mana = FGameplayAttributeData(100.f);
	ATTRIBUTE_ACCESSORS_BASIC(UDskGasAttributes, Mana)

	UPROPERTY()
	FGameplayAttributeData Energy = FGameplayAttributeData(100.f);
	ATTRIBUTE_ACCESSORS_BASIC(UDskGasAttributes, Energy)

	UPROPERTY()
	FGameplayAttributeData Ammo = FGameplayAttributeData(10.f);
	ATTRIBUTE_ACCESSORS_BASIC(UDskGasAttributes, Ammo)
};

UCLASS()
class DREAMSKILLGASTESTS_API ADskGasFighter : public AActor, public IAbilitySystemInterface
{
	GENERATED_BODY()

public:
	ADskGasFighter();
	virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override { return ASC; }

	UPROPERTY()
	TObjectPtr<UAbilitySystemComponent> ASC;

	UPROPERTY()
	TObjectPtr<UDskGasAttributes> Attributes;
};

/** One isolated game world per test. All three borrowed pointers expire with the fixture. */
struct DREAMSKILLGASTESTS_API FDskGasFixture
{
	FDskGasFixture();
	~FDskGasFixture();

	bool Open(FAutomationTestBase& Test);
	bool BeginPlay();
	bool Tick(float Seconds);
	UWorld* GetWorld() const;
	/** Bind the standard resources. Equip the returned adapter on the fighter's skill component. */
	UDreamSkillGASBackend* MakeBackend() const;

	ADskGasFighter* Fighter = nullptr;
	UAbilitySystemComponent* ASC = nullptr;
	UDskGasAttributes* Attributes = nullptr;

private:
	TUniquePtr<FTestWorldWrapper> World;
};
