// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill
{
	enum class EContactResult : uint8 { Ignored, Evaded, Perfect, Parried, Guarded, Hit, Break, Dead };
	struct FContactSpec
	{
		float Damage = 0;
		float PoiseDamage = 0;
		float LaunchSpeed = 0;
		float PushSpeed = 0;
		float StunSeconds = .17f;
		float FreezeSeconds = .052f;
		bool bParryable = true;
	};

	struct FContactResponse
	{
		EContactResult Result = EContactResult::Ignored;
		FVector Impulse = FVector::ZeroVector;
		float Damage = 0;
		float AttackerStop = 0;
		float VictimStop = 0;
		bool Confirmed() const { return Damage > 0; }
	};

	/** Optional local-clock policy. Apply once per accepted contact on the authority.
	 * The caller owns team checks, deduplication and the mapping of effects to specs. */
	struct DREAMSKILLCOMBAT_API FReactionState
	{
		float Health = 100;
		float Poise = 0;
		float MaxPoise = 0;
		float Freeze = 0;
		float Stun = 0;
		float Broken = 0;
		float Counter = 0;
		int32 AirHits = 0;
		bool bInvulnerable = false;
		bool bDodging = false;
		bool bPerfect = false;
		bool bParrying = false;
		bool bGuarding = false;

		/** Returns elapsed time left for movement and action clocks after a local hit stop. */
		float Advance(float Seconds, bool Grounded);
		FContactResponse Receive(const FContactSpec& Hit, FVector FromAttacker, bool Airborne);
	};

	/** One buffered intent. Higher-priority inputs may supersede older ones. */
	struct DREAMSKILLCOMBAT_API FCombatBuffer
	{
		FName Intent;
		double Expiry = 0;
		int32 Priority = 0;
		void Offer(FName Name, int32 Rank, double Now, double Duration);
		FName Peek(double Now) const;
		void Clear() { *this = {}; }
	};
}
