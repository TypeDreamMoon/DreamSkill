// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillResponse.h"

namespace UE::DreamSkill
{
	float FReactionState::Advance(float Seconds, bool Grounded)
	{
		if (!FMath::IsFinite(Seconds) || Seconds <= 0) { return 0; }
		const float Held = FMath::Min(Seconds, Freeze);
		Freeze -= Held;
		const float Delta = Seconds - Held;
		Stun = FMath::Max(0.f, Stun - Delta);
		Counter = FMath::Max(0.f, Counter - Delta);
		if (Broken > 0)
		{
			Broken = FMath::Max(0.f, Broken - Delta);
			if (Broken == 0) { Poise = MaxPoise; }
		}
		if (Grounded && Stun <= 0) { AirHits = 0; }
		return Delta;
	}

	FContactResponse FReactionState::Receive(const FContactSpec& Hit, FVector FromAttacker, bool Airborne)
	{
		using E = EContactResult;
		FContactResponse Out;
		if (Health <= 0 || bInvulnerable || !FMath::IsFinite(Hit.Damage) || Hit.Damage <= 0 ||
			!FMath::IsFinite(Hit.PoiseDamage) || !FMath::IsFinite(Hit.PushSpeed) || !FMath::IsFinite(Hit.LaunchSpeed) ||
			!FMath::IsFinite(Hit.StunSeconds) || !FMath::IsFinite(Hit.FreezeSeconds) || FromAttacker.ContainsNaN()) { return Out; }
		if (bDodging)
		{
			Out.Result = bPerfect ? E::Perfect : E::Evaded;
			if (bPerfect) { Counter = .85f; }
			return Out;
		}
		if (bParrying && Hit.bParryable)
		{
			Counter = 1.f;
			Out.Result = E::Parried;
			Out.AttackerStop = .12f;
			return Out;
		}
		const float Scale = bGuarding ? .22f : 1.f;
		Out.Damage = FMath::Min(Health, Scale * Hit.Damage);
		Health -= Out.Damage;
		Out.Result = bGuarding ? E::Guarded : E::Hit;
		const bool Armored = MaxPoise > 0 && Broken <= 0;
		if (Armored)
		{
			Poise = FMath::Max(0.f, Poise - Scale * FMath::Max(0.f, Hit.PoiseDamage));
			if (Poise <= 0) { Broken = 2.8f; Out.Result = E::Break; }
		}
		if (Health <= 0) { Out.Result = E::Dead; }
		Out.AttackerStop = FMath::Clamp(Hit.FreezeSeconds, 0.f, .25f);
		Out.VictimStop = Out.AttackerStop * 1.2f;
		Freeze = FMath::Max(Freeze, Out.VictimStop);
		if (!bGuarding && (!Armored || Broken > 0))
		{
			Stun = FMath::Max(Stun, FMath::Max(0.f, Hit.StunSeconds));
			Out.Impulse = FromAttacker.GetSafeNormal2D() * Hit.PushSpeed;
			if (Airborne) { ++AirHits; }
			Out.Impulse.Z = AirHits >= 3 ? -460.f : Hit.LaunchSpeed;
		}
		return Out;
	}

	void FCombatBuffer::Offer(FName Name, int32 Rank, double Now, double Duration)
	{
		if (Name.IsNone() || !FMath::IsFinite(Now) || !FMath::IsFinite(Duration) || Duration < 0 ||
			(!Peek(Now).IsNone() && Rank < Priority)) { return; }
		Intent = Name;
		Priority = Rank;
		Expiry = Now + Duration;
	}

	FName FCombatBuffer::Peek(double Now) const { return Now <= Expiry ? Intent : NAME_None; }
}
