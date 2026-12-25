// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCombatComponent.h"
#include "DreamSkillMotionDriver.h"
#include "DreamSkillSampling.h"

struct UDreamSkillCombatComponent::FRun final : FDreamSkillPreparedCombat
{
	struct FEvent
	{
		int32 AtMs;
		FName Effect, Role, Signal;
	};
	struct FShot
	{
		int32 AtMs = 0;
		FName Socket, Aim;
		FDreamSkillProjectileLaunch Launch;
	};
	struct FPrevious
	{
		double AtMs = -1;
		FDreamSkillHitPose Pose;
	};

	FDreamSkillActionHandle Handle;
	TSharedPtr<const FDreamSkillDefinition> Skill;
	const FDreamSkillAction* Action = nullptr;
	FDreamSkillSampling Ledger;
	FDreamSkillDefense Defense;
	TArray<FDreamSkillHitSample> Schedule;
	TArray<FShot> Shots;
	TArray<FEvent> Events;
	int32 NextEvent = 0;
	TMap<FName, float> Snapshot, Powers;
	TMap<int32, FPrevious> History;
	TMap<FName, FTransform> Before, After;
	TMap<int32, TSet<uint64>> Targets, Handled;
	TMap<TWeakObjectPtr<AActor>, uint64> ActorIds;
	TArray<TUniquePtr<FDreamSkillMotionDriver>> Moves;
	TArray<FVector> Directions;
	int32 NextHit = 0, NextShot = 0;
	int32 PreviousMs = 0, NowMs = 0;
	double LastWorldSeconds = -1., WorldStepSeconds = 0.;
	bool bMotion = false;

	uint64 Id(AActor* Actor)
	{
		if (const uint64* Existing = ActorIds.Find(Actor)) { return *Existing; }
		const uint64 Next = uint64(ActorIds.Num()) + 1;
		ActorIds.Add(Actor, Next);
		return Next;
	}
};
