// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class AActor;
class UCapsuleComponent;
struct FDreamSkillPairSpec;

/** One authoritative pair. Preparing only queries the scene. Ending the session leaves both bodies where they arrived. */
struct DREAMSKILLRUNTIME_API FDreamSkillPairMotion
{
	FName Variant;
	FTransform HeroGoal = FTransform::Identity;
	FTransform PartnerGoal = FTransform::Identity;
	FVector TravelOffset = FVector::ZeroVector;

	/** Actor origins, centimetres. The receiver anchors contact. Only world XY and yaw are authored. */
	static bool Solve(const FTransform& Hero, const FTransform& Partner, const FDreamSkillPairSpec& Spec,
		FTransform& OutHero, FTransform& OutPartner, FName& OutVariant, FString& Error);
	static FVector Travel(const FTransform& ContactHero, const FTransform& ContactPartner, const FDreamSkillPairSpec& Spec);
	static FTransform Interpolate(const FTransform& Start, const FTransform& Contact, float Alpha);

	bool Prepare(AActor* Hero, AActor* Partner, const FDreamSkillPairSpec& Spec, FString& Error);
	bool Apply(float AlignAlpha, float TravelAlpha, FString& Error);

private:
	struct FBody
	{
		TWeakObjectPtr<UCapsuleComponent> Capsule;
		FTransform Start = FTransform::Identity;
		FTransform Last = FTransform::Identity;
		float Radius = 0.f, HalfHeight = 0.f;
		TOptional<double> GroundZ;
	};
	FBody Initiator, Receiver;
	float Aligned = 0.f, Traveled = 0.f;
	bool bReady = false;
	bool bApplying = false;
};
