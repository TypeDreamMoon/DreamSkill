// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FDreamSkillAction;
struct FDreamSkillDefinition;

namespace UE::DreamSkill::Editor
{
	/** Stationary, upright capsule, world centimetres including both caps. */
	struct FDskDuelTarget
	{
		FVector Center = FVector::ZeroVector;
		double Radius = 34., HalfHeight = 88.;
	};

	struct FDskDuelState
	{
		// Preview timing only. DreamSkill does not prescribe a project's damage or stagger rules.
		static constexpr int32 ReactionMs = 300;
		static constexpr int32 ImpactMs = 75;
		int32 Count = 0;
		double FirstMs = -1., LastMs = -1.;
		FName Hit;
		FVector Point = FVector::ZeroVector;
		float ReactionAlpha = 0.f;
		bool bReacting = false, bImpact = false;
		FString Label;
	};

	/** Rebuild after edits to geometry, targets or animation. Sample is independent of playback order. */
	class FDskDuelPreview
	{
	public:
		bool Build(const FDreamSkillDefinition& Skill, const FDreamSkillAction& Action,
			TConstArrayView<FDskDuelTarget> Targets, TFunctionRef<bool(double, FName, FTransform&)> Lookup, FString& Error);
		void Sample(int32 AtMs, TArray<FDskDuelState>& Out) const;
		void Reset() { History.Reset(); }

	private:
		struct FContact
		{
			double AtMs;
			FName Hit;
			FVector Point;
		};
		TArray<TArray<FContact>> History;
	};
}
