// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillExpression.h"
#include "DreamSkillExtension.generated.h"

enum class EDreamSkillExtensionDomain : uint8
{
	Runtime = 1,
	Simulation = 2,
	Prediction = 4,
};
ENUM_CLASS_FLAGS(EDreamSkillExtensionDomain)

/** The name and version form the public capability ID. Execution is synchronous on the game thread. */
struct DREAMSKILLRUNTIME_API FDreamSkillExtensionSpec
{
	FName Name;
	int32 Version = 1;
	TArray<EDreamSkillUnit> Inputs;
	EDreamSkillUnit Output = EDreamSkillUnit::Scalar;
	EDreamSkillExtensionDomain Domains = EDreamSkillExtensionDomain::Runtime;
};

/** Implement only this entry point. Evaluation must be repeatable and free of side effects. */
UCLASS(Abstract, Blueprintable)
class DREAMSKILLRUNTIME_API UDreamSkillNumberProvider : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintImplementableEvent, Category = "DreamSkill")
	bool EvaluateNumbers(const TArray<FDreamSkillValue>& Arguments, FDreamSkillValue& Value) const;
};

/** Per-host capability catalog. Unregister before unloading a module. All methods run on the game thread. */
class DREAMSKILLRUNTIME_API FDreamSkillExtensionRegistry : FNoncopyable
{
public:
	using FFunction = TFunction<bool(TConstArrayView<FDreamSkillValue>, FDreamSkillValue&, FString&)>;
	using FCall = decltype(FDreamSkillExpressionContext::Call);

	/** Returns an invalid token on failure. A token cannot unregister a later registration of the same ID. */
	FGuid Register(const FDreamSkillExtensionSpec& Spec, FFunction Function, FString& Error);
	/** The caller owns the provider and keeps it alive while registered. */
	FGuid RegisterBlueprint(const FDreamSkillExtensionSpec& Spec, UDreamSkillNumberProvider* Provider, FString& Error);
	bool Unregister(FGuid Token);
	const FDreamSkillExtensionSpec* Find(FName Name, int32 Version) const;

	/** Bind one domain to the current registrations. Unspecified names select version 1.
	 * Unregistering or destroying the registry invalidates bound calls, even after re-registration.
	 */
	FCall Bind(EDreamSkillExtensionDomain Domain, TMap<FName, int32> Versions = {}) const;

private:
	struct FEntry;
	TMap<TPair<FName, int32>, TSharedPtr<FEntry>> Entries;
};
