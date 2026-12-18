// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "AttributeSet.h"
#include "AbilitySystemComponent.h"
#include "DskStarfallTests.generated.h"

/** Target-side project attribute used by the Starfall combat integration tests. */
UCLASS()
class UDskStarfallVitals : public UAttributeSet
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FGameplayAttributeData Health = FGameplayAttributeData(100.f);
	ATTRIBUTE_ACCESSORS_BASIC(UDskStarfallVitals, Health)
};
