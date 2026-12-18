// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillPairMotion.h"
#include "DreamSkillPairParticipant.h"

class UAnimMontage;
class UAnimInstance;
class UCharacterMovementComponent;
class AController;
struct FDreamSkillRequest;

struct FDreamSkillInteraction
{
	struct FSide
	{
		TWeakObjectPtr<UDreamSkillPairParticipant> Endpoint;
		TWeakObjectPtr<AController> Controller;
		TWeakObjectPtr<UCharacterMovementComponent> Movement;
		TWeakObjectPtr<UAnimInstance> Animator;
		TWeakObjectPtr<UAnimMontage> Playing;
		TWeakObjectPtr<UAnimSequenceBase> Source;
		FName Slot;
		int32 Keys[5] = {};
		int32 InstanceId = INDEX_NONE;
		uint8 PreviousMode = 0, CustomMode = 0;
		bool bPossessed = false, bAnimation = false, bLocked = false, bNotified = false;
	};

	~FDreamSkillInteraction();
	FName Prepare(const FDreamSkillRequest& Request);
	bool Begin(UDreamSkillComponent* InHost);
	bool Step(int32 LocalMs, FString& Error);
	void Finish();
	bool IsLocked() const { return bStarted && !bReleased; }
	bool CanInterrupt() const { return !Frame.bCommitted || Spec.bInterruptAfterCommit; }
	FDreamSkillPairFrame Frame;
	bool bReleased = false;
	bool bStopRequested = false;
private:
	friend struct FDreamSkillSession;
	TWeakObjectPtr<UDreamSkillComponent> Host;
	TWeakObjectPtr<AActor> PriorView, PairView;
	FDreamSkillPairSpec Spec;
	FDreamSkillPairMotion Motion;
	FDreamSkillPairRule Rule;
	FSide Sides[2];
	int32 Times[5] = {};
	int32 NextMarker = 1;
	bool bStarted = false;
	bool CheckActors(bool bJoined) const;
	bool Eligible() const;
	bool Setup(FSide& Side, AActor* Actor, FName Pose, int32 Duration);
	bool Lock(FSide& Side);
	void Unlock(FSide& Side);
	int32 LocalPose(const FSide& Side, int32 TimeMs) const;
	bool Present(int32 TimeMs, FName Marker, FString& Error);
};
