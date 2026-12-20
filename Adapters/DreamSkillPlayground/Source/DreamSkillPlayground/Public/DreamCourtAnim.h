// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Animation/AnimInstance.h"
#include "DreamCourtAnim.generated.h"

/** Game-thread samples for the DreamAnim locomotion graph. */
UCLASS(Transient, Blueprintable)
class DREAMSKILLPLAYGROUND_API UDreamCourtAnim : public UAnimInstance
{
	GENERATED_BODY()
public:
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
	UPROPERTY(BlueprintReadOnly, Transient, Category="Court") float RunAlpha = 0;
	UPROPERTY(BlueprintReadOnly, Transient, Category="Court") float AirAlpha = 0;
	UPROPERTY(BlueprintReadOnly, Transient, Category="Court") float StrideRate = 1;
	UPROPERTY(BlueprintReadOnly, Transient, Category="Court") float BackMix = 0;
	UPROPERTY(BlueprintReadOnly, Transient, Category="Court") float SideMix = 0;
	UPROPERTY(BlueprintReadOnly, Transient, Category="Court") float RightMix = 0;
	UPROPERTY(BlueprintReadOnly, Transient, Category="Court") float JumpTime = 0;
	UPROPERTY(BlueprintReadOnly, Transient, Category="Court") FVector GripLocation = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Transient, Category="Court") float GripAlpha = 0;
};
