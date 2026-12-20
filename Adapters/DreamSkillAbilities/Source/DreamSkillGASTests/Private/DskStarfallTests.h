// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskStarfallEffects.h"
#include "AttributeSet.h"
#include "AbilitySystemComponent.h"
#include "DreamSkillExecution.h"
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

namespace UE::DreamSkill::Tests::Starfall
{
	struct FRun;
	TSharedPtr<FRun> BeginWireBattle(UWorld& World, UDreamSkillSet& Set, FDreamSkillActionHandle& Out, FString& Error);
	bool AdvanceWireBattle(FRun& Run, int32 AtMs, FString& Report);
}
