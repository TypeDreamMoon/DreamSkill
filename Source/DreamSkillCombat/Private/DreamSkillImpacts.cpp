// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCombatComponent.h"
#include "DreamSkillCombatState.h"
#include "DreamSkillComponent.h"
#include "DreamSkillPresentationDriver.h"
#include "DreamSkillRouter.h"
#include "Engine/World.h"

bool UDreamSkillCombatComponent::ReadPose(FRun& Run, FName Name, double AtMs, FTransform& Out)
{
	if (PoseAt) { return PoseAt(Name, AtMs, Out) && !Out.ContainsNaN(); }
	const auto* End = Run.After.Find(Name);
	const auto* Start = Run.Before.Find(Name);
	if (!End || !Start || AtMs < Run.PreviousMs || AtMs > Run.NowMs) { return false; }
	if (AtMs == Run.NowMs) { Out = *End; return true; }
	if (Run.NowMs <= Run.PreviousMs) { return false; }
	// Interpolation is an explicit approximation between observed socket poses.
	// It never reuses a single end-of-frame transform for all missed samples.
	Out.Blend(*Start, *End, (AtMs - Run.PreviousMs) / (Run.NowMs - Run.PreviousMs));
	++Counters.Interpolated;
	return !Out.ContainsNaN();
}

bool UDreamSkillCombatComponent::ImmuneToStagger(double LocalMs) const
{
	if (!Current) { return false; }
	for (const auto& Clip : Current->Action->Clips)
	{
		if (Clip.Track == TEXT("defense") && Clip.Verb == TEXT("immune") && Clip.StartMs <= LocalMs && LocalMs < Clip.EndMs)
		{
			FString Type = Clip.Arguments;
			Type.RemoveSpacesInline();
			if (Type == TEXT("Control.Stagger")) { return true; }
		}
	}
	return false;
}

EDreamSkillDefense UDreamSkillCombatComponent::Defend(FName DamageType)
{
	auto Run = Current;
	if (!Run || !Host.IsValid() || Host->Current() != Run->Handle)
	{
		if (DamageType == TEXT("Damage.Direct"))
		{
			if (bParrying) { return EDreamSkillDefense::Parry; }
			if (bBlocking) { return EDreamSkillDefense::Block; }
		}
		return EDreamSkillDefense::Hit;
	}
	return Run->Defense.Resolve(*Run->Action, Run->Handle, Host->Snapshot().LocalMs, DamageType, bBlocking, bParrying,
		[&](FName Name, const TArray<FString>& Calls)
		{
			if (Routes.IsValid()) { Routes->Grant(Run->Handle, Name); }
			if (Host.IsValid()) { Host->NotifyPresentation({Run->Handle, FGuid::NewGuid(), {}, Calls}); }
			OnHandler.Broadcast(Name, GetOwner(), Calls);
		});
}

namespace UE::DreamSkill::Combat
{
	static bool Accepted(AActor& Actor, FName DamageType)
	{
		auto* Defender = Actor.FindComponentByClass<UDreamSkillCombatComponent>();
		return !Defender || Defender->Defend(DamageType) == EDreamSkillDefense::Hit;
	}
}

bool UDreamSkillCombatComponent::DispatchHit(FRun& Run, int32 SampleIndex)
{
	const auto& Sample = Run.Schedule[SampleIndex];
	const auto& Event = Run.Action->HitEvents[Sample.EventIndex];
	const auto& Hit = *Run.Skill->FindHit(Event.Hit);
	auto& History = Run.History.FindOrAdd(Sample.EventIndex);
	FDreamSkillHitPose Pose;
	if (Hit.Shape == EDreamSkillHitShape::SocketSweep)
	{
		FTransform From, To;
		if (!ReadPose(Run, Hit.From, Sample.AtMs, From) || !ReadPose(Run, Hit.To, Sample.AtMs, To))
		{
			return Fault(Run, TEXT("MissingSocketHistory"));
		}
		Pose.From = From.GetLocation();
		Pose.To = To.GetLocation();
	}
	else if (!ReadPose(Run, Hit.Socket.IsNone() ? Hit.Origin : Hit.Socket, Sample.AtMs, Pose.Origin))
	{
		return Fault(Run, TEXT("MissingShapeHistory"));
	}

	TArray<FDreamSkillContact> Contacts;
	const double PreviousMs = History.AtMs;
	if (!FDreamSkillCollision::Query(GetOwner(), Hit, Pose, PreviousMs >= 0 ? &History.Pose : nullptr,
		Sample.bClosing, Objects, Contacts, Failure)) { return Fault(Run, TEXT("CollisionQuery")); }
	History = { Sample.AtMs, Pose };
	if (Sample.bClosing) { ++Counters.ClosingSweeps; } else { ++Counters.Samples; }

	auto& Targets = Run.Targets.FindOrAdd(Sample.EventIndex);
	for (const auto& Contact : Contacts)
	{
		AActor* Target = Contact.Target.Get();
		if (!Target || Target == GetOwner() || (CanTarget && !CanTarget(Hit.Filter, *Target)) || !IsValid(Target)) { continue; }
		const uint64 Key = TargetId ? TargetId(*Target) : Run.Id(Target);
		if (!Key || (MaxTargetsPerEvent > 0 && Targets.Num() >= MaxTargetsPerEvent && !Targets.Contains(Key))) { continue; }
		const double At = PreviousMs < 0 ? Sample.AtMs : FMath::Lerp(PreviousMs, Sample.AtMs, Contact.Fraction);
		if (!Run.Ledger.Eligible(Sample.EventIndex, Key, At, Hit.RepeatIntervalMs)) { continue; }
		if (bCheckVisibility)
		{
			FCollisionQueryParams Params(SCENE_QUERY_STAT(DreamSkillVisibility), false, GetOwner());
			Params.AddIgnoredActor(Target);
			if (GetWorld()->LineTraceTestByChannel(GetOwner()->GetActorLocation(), Contact.Point, ECC_Visibility, Params)) { continue; }
		}
		FDreamSkillImpact Impact;
		Impact.Source = GetOwner();
		Impact.Target = Target;
		Impact.Handle = Run.Handle;
		Impact.Skill = Run.Skill->SkillId;
		Impact.Hit = Hit.Id;
		Impact.Effect = Hit.Effect;
		Impact.AtMs = At;
		Impact.Point = Contact.Point;
		Impact.EventIndex = Sample.EventIndex;
		Impact.Power = Run.Powers.FindChecked(Hit.Id);
		Impact.Snapshot = Run.Snapshot;
		if (!UE::DreamSkill::Combat::Accepted(*Target, TEXT("Damage.Direct")) || !Impact.Target.IsValid() ||
			!ApplyEffect || !ApplyEffect(Impact))
		{
			++Counters.Denied;
			continue;
		}
		Run.Ledger.Confirm(Sample.EventIndex, Key, At);
		Targets.Add(Key);
		++Counters.Confirmed;
		OnImpact.Broadcast(Impact);
		for (int32 I = 0; I < Run.Action->Handlers.Num(); ++I)
		{
			const auto& Handler = Run.Action->Handlers[I];
			if (Handler.Event != TEXT("OnHit") || Handler.Subject != Hit.Id) { continue; }
			if (!Handler.Once.IsNone())
			{
				auto& Seen = Run.Handled.FindOrAdd(I);
				const uint64 Scope = Handler.Once == TEXT("PerTarget") ? Key : 0;
				if (Seen.Contains(Scope)) { continue; }
				Seen.Add(Scope);
			}
			if (Host.IsValid()) { Host->NotifyPresentation({Run.Handle, FGuid::NewGuid(), Impact.Point, Handler.Calls}); }
			OnHandler.Broadcast(Hit.Id, Impact.Target.Get(), Handler.Calls);
		}
	}
	return true;
}

bool UDreamSkillCombatComponent::DispatchProjectile(FRun& Run, int32 LaunchIndex)
{
	auto& Shot = Run.Shots[LaunchIndex];
	if (!Aim || !Aim(Shot.Socket, Shot.Aim, Shot.AtMs, Shot.Launch.Origin, Shot.Launch.Direction))
	{
		return Fault(Run, TEXT("ProjectileAimFailed"));
	}
	auto* Flight = ADreamSkillProjectileActor::Spawn(Shot.Launch);
	if (!Flight) { return Fault(Run, TEXT("ProjectileSpawnFailed")); }
	++Counters.Spawned;
	// The flight owns the binding and captured values. It does not look up the current
	// foreground skill and remains valid even if its source action has been cancelled.
	Flight->OnHit.AddLambda([Receiver = TWeakObjectPtr<UDreamSkillCombatComponent>(this),
		Apply = ApplyEffect, FiredAt = Shot.AtMs](const FDreamSkillProjectileLaunch& Launch, const FHitResult& Contact)
	{
		AActor* Target = Contact.GetActor();
		if (!IsValid(Target) || !UE::DreamSkill::Combat::Accepted(*Target, TEXT("Damage.Direct")) || !IsValid(Target)) { return; }
		FDreamSkillImpact Impact;
		Impact.Source = Launch.Caster;
		Impact.Target = Target;
		Impact.Handle = Launch.Handle;
		Impact.Skill = Launch.SkillId;
		Impact.Hit = Launch.Definition.Id;
		Impact.Effect = Launch.Definition.Effect;
		Impact.AtMs = FiredAt;
		Impact.Point = Contact.ImpactPoint;
		Impact.Snapshot = Launch.Snapshot;
		Impact.Power = Launch.Power;
		if (Apply && Apply(Impact) && Receiver.IsValid()) { Receiver->OnImpact.Broadcast(Impact); }
	});
	OnProjectile.Broadcast(Flight);
	if (Shot.Launch.bAutoAdvance && IsValid(Flight))
	{
		// A launch can fall between two action samples (including slowed montage clocks).
		// Only account for world time since that crossing. Manual simulations retain sole
		// ownership of their projectile clock, including partial steps.
		const int32 Span = Run.NowMs - Run.PreviousMs;
		const double Fraction = Span > 0 ? FMath::Clamp(double(Run.NowMs - Shot.AtMs) / Span, 0., 1.) : 0.;
		Flight->StartAutoFlight(Run.WorldStepSeconds * Fraction);
	}
	return true;
}
