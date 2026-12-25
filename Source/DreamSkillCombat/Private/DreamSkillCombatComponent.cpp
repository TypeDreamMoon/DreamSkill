// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCombatComponent.h"
#include "DreamSkillCombatState.h"
#include "DreamSkillComponent.h"
#include "DreamSkillNumbers.h"
#include "DreamSkillRouter.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Curves/CurveFloat.h"
#include "GameFramework/Character.h"

namespace UE::DreamSkill::Combat
{
	static bool ReadAnchor(AActor* Owner, USceneComponent* Weapon, FName Name, FTransform& Out)
	{
		if (Name.IsNone() || Name == TEXT("Self")) { Out = Owner->GetActorTransform(); }
		else if (IsValid(Weapon) && Weapon->DoesSocketExist(Name))
		{
			Out = Weapon->GetSocketTransform(Name, RTS_World);
		}
		else { return false; }
		return !Out.ContainsNaN();
	}
}

bool UDreamSkillCombatComponent::Bind(UDreamSkillComponent* InHost, UDreamSkillRouter* Router)
{
	if (!IsValid(InHost) || (Router && (!IsValid(Router) || Router->GetOwner() != GetOwner())) ||
		(Host.IsValid() && Host.Get() != InHost && Host->Combat() == this) || !InHost->BindCombat(this)) { return false; }
	Host = InHost;
	Routes = Router;
	return true;
}

FName UDreamSkillCombatComponent::Prepare(const FDreamSkillRequest& Request, int64 ExecutionMs, TSharedPtr<FDreamSkillPreparedCombat>& Out)
{
	using namespace UE::DreamSkill::Combat;
	Out.Reset();
	Failure.Reset();
	const auto* Action = Request.Action();
	if (!Host.IsValid() || Host->Combat() != this || !Action || !GetOwner() || !GetOwner()->HasAuthority()) { return TEXT("CombatOwner"); }
	auto Run = MakeShared<FRun>();
	Run->Skill = Request.Definition;
	Run->Action = Action;
	Run->Handle = Request.Handle;
	if (!FDreamSkillSampling::Build(*Run->Skill, *Action, Run->Schedule, Failure)) { return TEXT("HitSchedule"); }
	if (Capture && !Capture(Request, ExecutionMs, Run->Snapshot)) { return TEXT("Snapshot"); }
	for (const auto& Pair : Run->Snapshot)
	{
		if (Pair.Key.IsNone() || !FMath::IsFinite(Pair.Value)) { return TEXT("Snapshot"); }
	}
	FDreamSkillCalculation Calculation(Request, Numbers, Run->Snapshot, ExecutionMs, Request.FrameRate);
	if (!EvaluatePower && !Calculation.CaptureAction(Run->Snapshot, Failure)) { return TEXT("Snapshot"); }
	auto Power = [&](const FString& Formula, float& Value)
	{
		if (Formula.IsEmpty()) { Value = 0.f; return true; }
		const bool bOk = EvaluatePower ? EvaluatePower(Formula, Run->Snapshot, Value) : Calculation.Power(Formula, Value, Failure);
		return bOk && FMath::IsFinite(Value);
	};
	auto Anchor = [&](FName Name)
	{
		if (PoseAt || Run->After.Contains(Name)) { return true; }
		return ReadAnchor(GetOwner(), Weapon, Name, Run->After.Add(Name));
	};
	for (const auto& Event : Action->HitEvents)
	{
		const auto* Hit = Run->Skill->FindHit(Event.Hit);
		if (!Hit || !ApplyEffect || (!Hit->Filter.IsNone() && !CanTarget)) { return TEXT("HitBinding"); }
		if (!Run->Powers.Contains(Hit->Id) && !Power(Hit->Power, Run->Powers.Add(Hit->Id))) { return TEXT("HitPower"); }
		const bool bSweep = Hit->Shape == EDreamSkillHitShape::SocketSweep;
		if (bSweep ? !Anchor(Hit->From) || !Anchor(Hit->To) : !Anchor(Hit->Socket.IsNone() ? Hit->Origin : Hit->Socket))
		{
			return TEXT("HitAnchor");
		}
	}
	for (const auto& Clip : Action->Clips)
	{
		if (Clip.Track == TEXT("event"))
		{
			if (!ApplyTimedEffect) { return TEXT("TimedEffectBinding"); }
			TArray<FString> Words;
			Clip.Arguments.ParseIntoArrayWS(Words);
			if (Clip.Verb != TEXT("apply") || Words.Num() < 6 || Words[1] != TEXT("to") ||
				Words[3] != TEXT("then") || Words[4] != TEXT("emit")) { return TEXT("TimedEffectSyntax"); }
			FString Signal;
			for (int32 I = 5; I < Words.Num(); ++I) { Signal += Words[I]; }
			if (Words[0].Len() >= NAME_SIZE || Words[2].Len() >= NAME_SIZE || Signal.Len() >= NAME_SIZE) { return TEXT("TimedEffectSyntax"); }
			FRun::FEvent Event{Clip.StartMs, FName(*Words[0]), FName(*Words[2]), FName(*Signal)};
			if (Event.Effect.IsNone() || Event.Role.IsNone() || Event.Signal.IsNone()) { return TEXT("TimedEffectSyntax"); }
			Run->Events.Add(Event);
			continue;
		}
		if (Clip.Track != TEXT("projectile")) { continue; }
		TArray<FString> Args;
		Clip.Arguments.ParseIntoArrayWS(Args);
		if (Args.Num() != 5 || Args[1] != TEXT("at") || Args[3] != TEXT("toward") ||
			Args.ContainsByPredicate([](const FString& S) { return S.Len() >= NAME_SIZE; })) { return TEXT("ProjectileSyntax"); }
		const FName Name(*Args[0]);
		const auto* Def = Run->Skill->Projectiles.FindByPredicate([&](const auto& D) { return D.Id == Name; });
		if (!Def || !ApplyEffect || !Aim || (!Def->Filter.IsNone() && !CanTarget)) { return TEXT("ProjectileBinding"); }
		auto& Shot = Run->Shots.AddDefaulted_GetRef();
		Shot.AtMs = Clip.StartMs;
		Shot.Socket = FName(*Args[2]);
		Shot.Aim = FName(*Args[4]);
		auto& Launch = Shot.Launch;
		Launch.Caster = GetOwner();
		Launch.Target = LockedTarget;
		Launch.Class = ProjectileClasses.FindRef(Def->Actor);
		Launch.SkillId = Run->Skill->SkillId;
		Launch.Handle = Request.Handle;
		Launch.Definition = *Def;
		Launch.Snapshot = Run->Snapshot;
		Launch.bAutoAdvance = !bManualProjectiles;
		if (!Power(Def->Power, Launch.Power)) { return TEXT("ProjectilePower"); }
		if (!Aim(Shot.Socket, Shot.Aim, 0, Launch.Origin, Launch.Direction) || Launch.Origin.ContainsNaN() ||
			Launch.Direction.ContainsNaN() || Launch.Direction.IsNearlyZero()) { return TEXT("ProjectileAim"); }
		Launch.IsTarget = [Filter = Def->Filter, Accept = CanTarget](AActor& Target) { return !Accept || Accept(Filter, Target); };
	}
	Run->Events.StableSort([](const FRun::FEvent& A, const FRun::FEvent& B) { return A.AtMs < B.AtMs; });
	Run->Shots.StableSort([](const FRun::FShot& A, const FRun::FShot& B) { return A.AtMs < B.AtMs; });

	Run->bMotion = bEnableMotion && !Action->Motions.IsEmpty();
	if (Run->bMotion)
	{
		if (!Cast<ACharacter>(GetOwner())) { return TEXT("MotionCharacter"); }
		Run->Moves.SetNum(Action->Motions.Num());
		for (const auto& Motion : Action->Motions)
		{
			if (!Motion.Curve.IsNone() && !IsValid(Curves.FindRef(Motion.Curve).Get())) { return TEXT("MotionCurve"); }
			FVector V = GetOwner()->GetActorForwardVector();
			if (Motion.Source != EDreamSkillMotionSource::RootMotion && Motion.Target != TEXT("Forward") &&
				(!ResolveMotion || !ResolveMotion(Motion.Target, V))) { return TEXT("MotionTarget"); }
			if (V.ContainsNaN()) { return TEXT("MotionTarget"); }
			Run->Directions.Add(V);
		}
	}
	Out = MoveTemp(Run);
	return NAME_None;
}

bool UDreamSkillCombatComponent::BeginAction(const FDreamSkillRequest& Request, const TSharedPtr<FDreamSkillPreparedCombat>& Prepared)
{
	if (!Prepared || Current || !Host.IsValid() || Host->Current() != Request.Handle) { return false; }
	Current = StaticCastSharedPtr<FRun>(Prepared);
	Counters = {};
	return Advance(Request.Handle, 0, MAX_dbl);
}

bool UDreamSkillCombatComponent::Fault(FRun& Run, FName Reason)
{
	if (Counters.Fault.IsNone())
	{
		Counters.Fault = Reason;
		if (Failure.IsEmpty()) { Failure = Reason.ToString(); }
		OnFault.Broadcast(Run.Handle, Reason);
	}
	return false;
}

bool UDreamSkillCombatComponent::Advance(const FDreamSkillActionHandle& Handle, int32 LocalMs, double Cutoff)
{
	auto Run = Current;
	if (!Run || Run->Handle != Handle || !Host.IsValid() || Handle != Host->Current() ||
		!GetOwner()->HasAuthority() || LocalMs < Run->NowMs || !Counters.Fault.IsNone()) { return false; }
	if (Run->NextShot < Run->Shots.Num())
	{
		const UWorld* World = GetWorld();
		const double Time = World ? World->GetTimeSeconds() : -1.;
		Run->WorldStepSeconds = Run->LastWorldSeconds >= 0. ? FMath::Max(0., Time - Run->LastWorldSeconds) : 0.;
		Run->LastWorldSeconds = Time;
	}
	Run->PreviousMs = Run->NowMs;
	Run->NowMs = LocalMs;
	Run->Before = Run->After;
	for (auto& Pair : Run->After)
	{
		if (!UE::DreamSkill::Combat::ReadAnchor(GetOwner(), Weapon, Pair.Key, Pair.Value)) { return Fault(*Run, TEXT("PoseMissing")); }
	}
	if (Cutoff > LocalMs && Run->bMotion && !UpdateMotion(*Run, LocalMs)) { return false; }
	while (Current == Run)
	{
		const double HitAt = Run->Schedule.IsValidIndex(Run->NextHit) ? Run->Schedule[Run->NextHit].AtMs : MAX_dbl;
		const double FireAt = Run->Shots.IsValidIndex(Run->NextShot) ? Run->Shots[Run->NextShot].AtMs : MAX_dbl;
		const double EventAt = Run->Events.IsValidIndex(Run->NextEvent) ? Run->Events[Run->NextEvent].AtMs : MAX_dbl;
		const double At = FMath::Min3(HitAt, FireAt, EventAt);
		if (At > LocalMs || At >= Cutoff) { break; }
		if (!Host.IsValid() || !BeforeEvent(*Host, Handle, At) || Current != Run) { return false; }
		if (EventAt == At)
		{
			const auto& Event = Run->Events[Run->NextEvent++];
			if (!ApplyTimedEffect || !ApplyTimedEffect(Handle, Event.Effect, Event.Role))
			{
				return Fault(*Run, TEXT("TimedEffectFailed"));
			}
			if (Current == Run) { OnGameplayEvent.Broadcast(Handle, Event.Signal, Event.AtMs); }
		}
		else if (HitAt <= FireAt)
		{
			if (!DispatchHit(*Run, Run->NextHit++)) { return false; }
		}
		else if (!DispatchProjectile(*Run, Run->NextShot++)) { return false; }
	}
	return Current == Run;
}

bool UDreamSkillCombatComponent::UpdateMotion(FRun& Run, int32 AtMs)
{
	for (int32 I = 0; I < Run.Moves.Num(); ++I)
	{
		const auto& Motion = Run.Action->Motions[I];
		auto& Move = Run.Moves[I];
		if (AtMs >= Motion.EndMs)
		{
			if (Move && Motion.Source != EDreamSkillMotionSource::RootMotionSource) { Move->Stop(Run.Handle); Move.Reset(); }
			if (!Move && Run.PreviousMs < Motion.StartMs) { return Fault(Run, TEXT("MissedMotionWindow")); }
			continue;
		}
		if (AtMs < Motion.StartMs || Move) { continue; }
		Move = MakeUnique<FDreamSkillMotionDriver>();
		auto* Character = CastChecked<ACharacter>(GetOwner());
		const auto Reason = Move->Start(*Character, Run.Handle, Motion, Run.Directions[I],
			Curves.FindRef(Motion.Curve).Get(), AtMs - Motion.StartMs);
		if (!Reason.IsNone()) { return Fault(Run, Reason); }
	}
	return true;
}

void UDreamSkillCombatComponent::EndAction(const FDreamSkillActionHandle& Handle, bool bInterrupted)
{
	if (!Current || Handle != Current->Handle) { return; }
	auto Prior = MoveTemp(Current);
	for (auto& Move : Prior->Moves) { if (Move) { Move->Stop(Handle, bInterrupted); } }
}

void UDreamSkillCombatComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	if (Current) { EndAction(Current->Handle, true); }
	Super::EndPlay(Reason);
}

void UDreamSkillCombatComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (Current) { EndAction(Current->Handle, true); }
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
