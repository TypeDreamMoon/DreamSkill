// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillExecution.h"
#include "GameFramework/RootMotionSource.h"
#include "DreamSkillMotionDriver.generated.h"

/** Force stores total displacement. StrengthOverTime stores a cumulative, normalized curve. */
USTRUCT()
struct DREAMSKILLCOMBAT_API FDreamSkillDisplacementSource : public FRootMotionSource_ConstantForce
{
	GENERATED_BODY()

	virtual FRootMotionSource* Clone() const override { return new FDreamSkillDisplacementSource(*this); }
	virtual UScriptStruct* GetScriptStruct() const override { return StaticStruct(); }
	virtual void PrepareRootMotion(float SimulationTime, float MovementTickTime,
		const ACharacter& Character, const UCharacterMovementComponent& MoveComponent) override;
};

template<>
struct TStructOpsTypeTraits<FDreamSkillDisplacementSource> : TStructOpsTypeTraitsBase2<FDreamSkillDisplacementSource>
{
	enum { WithNetSerializer = true, WithCopy = true };
};

/**
 * Game thread, one driver per active XY window. Requires a registered character movement
 * component. The host supplies a world direction for RMS or a world position for Warp.
 * Warp requires a registered MotionWarping component with an initialized character adapter
 * and a playing root montage with a matching notify window or registered modifier.
 * Playback and the modifier belong to the animation layer, including their cancellation.
 */
class DREAMSKILLCOMBAT_API FDreamSkillMotionDriver
{
public:
	FDreamSkillMotionDriver();
	~FDreamSkillMotionDriver();
	FDreamSkillMotionDriver(const FDreamSkillMotionDriver&) = delete;
	FDreamSkillMotionDriver& operator=(const FDreamSkillMotionDriver&) = delete;

	/** NAME_None on success. ElapsedMs is relative to the window start. Never replay a missed window. */
	FName Start(ACharacter& Character, const FDreamSkillActionHandle& Handle, const FDreamSkillMotion& Motion,
		const FVector& WorldTarget, const UCurveFloat* Curve = nullptr, int32 ElapsedMs = 0);

	/** On interruption call before stopping the montage. CMC removes RMS on its next update. */
	bool Stop(const FDreamSkillActionHandle& Handle, bool bInterrupted = false);

private:
	struct FBinding;
	TUniquePtr<FBinding> Binding;
};
