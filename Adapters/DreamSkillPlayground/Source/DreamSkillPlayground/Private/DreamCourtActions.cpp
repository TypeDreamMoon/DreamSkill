// Copyright DreamMoon. All Rights Reserved.

#include "DreamCourt.h"
#include "DreamSkillAnimator.h"
#include "CourtScore.h"
#include "Components/AudioComponent.h"
#include "DreamSkillCombatComponent.h"
#include "DreamSkillComponent.h"
#include "DreamSkillPresentationComponent.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

void ADreamCourtFighter::Face(AActor* Other)
{
	const FVector Dir = (Other->GetActorLocation()-GetActorLocation()).GetSafeNormal2D();
	if (!Dir.IsNearlyZero()) { SetActorRotation(Dir.Rotation()); }
}

int32 ADreamCourtFighter::Marker(FName Name) const
{
	return Action ? Action->Markers.FindRef(Name) : 0;
}

void ADreamCourtFighter::SyncGuard()
{
	State.bInvulnerable = Move == TEXT("Ultimate") || Move == TEXT("Execute");
	State.bDodging = Move == TEXT("Dodge") && Local < 290;
	State.bPerfect = State.bDodging && Local < Marker("Grace");
	State.bParrying = Move == TEXT("Guard") && Local < Marker("Deflect");
	State.bGuarding = Move == TEXT("Guard") && !State.bParrying;
}

void ADreamCourtFighter::EndScore()
{
	if (bScoring && Action && Local < Action->DurationMs) { UE::GlassCourt::StopScore(Voice.Get(), *this); }
	bScoring = false;
	Voice.Reset();
}

void ADreamCourtFighter::SkipPerformance()
{
	if (bSkip || (Move!="Ultimate" && Move!="Execute")) { return; }
	if (!Show->Skip(Skills->Current())) { return; }
	bSkip = true;
	EndScore();
	Court->Record(Move=="Ultimate" ? "Skip" : "SkipPair");
}

void ADreamCourtFighter::CancelMove()
{
	DropPrismPlan();
	EndScore();
	if (Move == TEXT("Execute")) { ReleaseExecution(); }
	if (Skills->IsActiveSkill()) { Skills->Stop(Skills->Current(),true); }
	if (Skills->IsRecovering()) { Skills->Recover(); }
	Move = NAME_None;
	Action = nullptr;
	Local = 0;
	bConfirmed = false;
	SyncGuard();
}

bool ADreamCourtFighter::StartMove(FName Intent)
{
	if (State.Health <= 0 || State.Stun > 0 || State.Broken > 0 || bCaught || !Partner || Partner->State.Health<=0) { return false; }
	if (Cooldown(Intent)>0) { return false; }
	const auto* Skill = Set->FindSkill(Intent);
	if (!Skill || Energy < Skill->Cost.FindRef(TEXT("Energy"))) { return false; }
	if (Intent == TEXT("Execute") && !Partner->ReadyToFinish()) { return false; }
	if (Intent == TEXT("Counter") && State.Counter <= 0) { return false; }
	if (Intent == TEXT("Light") && Move == Intent)
	{
		const int32 Index = Skills->Current().Generation;
		if (Index >= 5 || !Skills->Snapshot().OpenWindows.Contains(TEXT("Link"))) { return false; }
		const FName Next(*FString::Printf(TEXT("Cut%d"), Index+1));
		const auto Reply = Skills->EnterAction(Skills->Current(), Next);
		if (!Reply.Committed()) { return false; }
		Action = Skill->FindAction(Next);
		Court->Record(Next);
		Local = 0;
		bConfirmed = false;
		Face(Partner);
		return true;
	}
	if (!Move.IsNone())
	{
		const bool Defensive = Intent == TEXT("Dodge") || Intent == TEXT("Guard");
		const bool CanCancel = (Defensive && Skills->Snapshot().OpenWindows.Contains(TEXT("Evade"))) ||
			(Intent == TEXT("Counter") && State.Counter > 0) ||
			(bConfirmed && Move == TEXT("Light") && Local >= Marker("Impact")+55);
		if (!CanCancel) { return false; }
		CancelMove();
		Court->Record("Cancel");
	}
	if (Intent != TEXT("Dodge") && (bEnemy || Court->bLock || Intent=="Execute")) { Face(Partner); }
	Direction = GetActorForwardVector();
	if (Intent == TEXT("Dodge"))
	{
		const FVector2D Axis = Court->Axis;
		Direction = Axis.IsNearlyZero() ? -GetActorForwardVector() :
			FRotator(0,Court->Yaw,0).RotateVector(FVector(Axis.Y,Axis.X,0)).GetSafeNormal2D();
	}
	if (Intent == TEXT("Ultimate"))
	{
		const bool bReuse = PlannedPrismAnchor.IsSet() && Clock <= PrismPlanExpiry &&
			GetActorTransform().Equals(PlannedPrismAnchor.GetValue(), .01);
#if !UE_BUILD_SHIPPING
		if (PlannedPrismAnchor.IsSet())
		{
			const auto Space = Show->SpaceStatus(Court->PC);
			UE_LOG(LogTemp, Display, TEXT("DSKCOURT planned reuse=%d ready=%d captures=%d rejected=%d fallback=%d"),
				int32(bReuse), int32(Space.bReady), Space.Captures, Space.Rejected, int32(Space.bFallback));
		}
#endif
		if (bReuse) { PlannedPrismAnchor.Reset(); }
		else
		{
			BindPrism();
			Show->PrewarmSpace(Court->PC, Intent, TEXT("Cast"));
		}
	}
	else { DropPrismPlan(); }
	const auto Reply = Skills->Request(Intent);
	if (!Reply.Committed())
	{
		if (Intent == TEXT("Ultimate")) { Show->CancelPrewarm(Court->PC); }
		UE_LOG(LogTemp, Warning, TEXT("DSKCOURT denied=%s reason=%s anim=%s combat=%s"), *Intent.ToString(),
			*Reply.Reason.ToString(), *Animator->LastError(), *Combat->LastError());
		return false;
	}
	Move = Intent;
	Action = Skill->FindAction(Skills->Current().ActionId);
	Local = 0;
	bSkip = bConfirmed = false;
	if (Move == TEXT("Counter")) { State.Counter = 0; }
	if (Move == TEXT("Air"))
	{
		bAirSpent = true;
		LaunchCharacter(FVector(0,0,-850),false,true);
	}
	if (Move == TEXT("Execute")) { StartExecution(); }
	if (!bEnemy && (Move=="Execute" || Move=="Ultimate"))
	{
		Voice = UE::GlassCourt::PlayScore(*this,Move=="Execute");
		bScoring = true;
	}
	SyncGuard();
	if (!bEnemy)
	{
		Court->Record(Intent);
		if (Intent == TEXT("Light")) { Court->Record("Cut1"); }
		if (Animator->Playback(Skills->Current())) { Court->Record("Montage"); }
	}
	return true;
}

void ADreamCourtFighter::TryInput(FName Intent)
{
#if WITH_EDITOR
	auto Report = [this](FName Input, FName Reason)
	{
		if (Skills) { Skills->OnDebugEvent.Broadcast(TEXT("CourtInput"), Input, Reason); }
	};
	Report(Intent, NAME_None);
#endif
	if (bEnemy || State.Health<=0 || State.Broken>0 || bCaught || Move==TEXT("Ultimate") || Move==TEXT("Execute")) { return; }
	if (Intent==TEXT("Light"))
	{
		if (State.Counter>0) { Intent="Counter"; }
		else if (GetCharacterMovement()->IsFalling())
		{
			if (bAirSpent) { return; }
			Intent="Air";
		}
	}
	if (Cooldown(Intent)>0)
	{
#if WITH_EDITOR
		Report(Intent, TEXT("Cooldown"));
#endif
		return;
	}
	if (Intent=="Execute" && !Partner->ReadyToFinish())
	{
#if WITH_EDITOR
		Report(Intent, TEXT("NotReadyToFinish"));
#endif
		Court->Signal(TEXT("Break guard and move closer"));
		return;
	}
	if (Intent=="Ultimate" && Energy<100)
	{
#if WITH_EDITOR
		Report(Intent, TEXT("Energy"));
#endif
		Court->Signal(TEXT("Build 100 focus"));
		return;
	}
	const int32 Rank = Intent=="Counter" ? 4 : Intent=="Guard" || Intent=="Dodge" ? 3 : Intent=="Light" ? 1 : 2;
	Buffer.Offer(Intent, Rank, Clock, Set->InputBufferMs*.001);
#if WITH_EDITOR
	Report(Intent, Buffer.Peek(Clock) == Intent ? TEXT("Buffered") : TEXT("NotBuffered"));
#endif
}

void ADreamCourtFighter::Step(float Seconds)
{
	if (bStaggerPending)
	{
		bStaggerPending = false;
		CancelMove();
		if (State.Health>0) { React("Hurt"); }
	}
	auto* Motor = GetCharacterMovement();
	const bool Grounded = Motor->IsMovingOnGround();
	if (Grounded) { bAirSpent = false; }
	const float Dt = State.Advance(Seconds,Grounded);
	CustomTimeDilation = Dt>0 ? 1.f : .001f;
	GetMesh()->bPauseAnims = Dt<=0;
	Clock += Dt;
	if (PlannedPrismAnchor.IsSet() && Clock > PrismPlanExpiry) { DropPrismPlan(); }
	HitFlash = FMath::Max(0.f, HitFlash-Seconds);
	UpdateWeapon();
	if (State.Health<=0)
	{
		if (!bDeathPose) { CancelMove(); React("Dead"); bDeathPose=true; Court->Record(bEnemy?"Victory":"Defeat"); }
		Knockdown += Dt;
		if (Knockdown>.77f) { GetMesh()->bPauseAnims = true; }
		return;
	}
	if (Dt<=0 || bCaught) { return; }
	if (bEnemy && Phase==1 && State.Health<=MaxHP*.5f)
	{
		Phase=2;
		Motor->MaxWalkSpeed=405;
		Court->Signal(TEXT("REGENT   /   PHASE II"),.45f);
		Court->Record("Phase2");
	}
	if (Action)
	{
		const float Previous = Local;
		Local = FMath::Min(float(Action->DurationMs), Local+Dt*1000);
		if (Move=="Execute" && Previous<Marker("Align"))
		{
			const float Alpha = FMath::SmoothStep(0.f, float(Marker("Align")), Local);
			SetActorLocation(FMath::Lerp(BindStart, BindGoal, Alpha), true);
			// An obstruction cannot let a missed pair apply its contact.
			if (Local>=Marker("Align") && FVector::Dist2D(GetActorLocation(), BindGoal)>3.)
			{
				CancelMove();
				Court->Signal(TEXT("No room for the finish"));
				return;
			}
		}
		SyncGuard();
		const auto Handle = Skills->Current();
		const int32 Sample = FMath::FloorToInt(Local);
		if (Sample > Skills->Snapshot().LocalMs && !Skills->AdvanceTo(Handle, Sample))
		{
			UE_LOG(LogTemp, Warning, TEXT("DSKCOURT interrupted %s at=%d anim=%s combat=%s"), *Move.ToString(), Sample, *Animator->LastError(), *Combat->LastError());
			CancelMove();
			return;
		}
		if (Move=="Ultimate")
		{
			const auto Status = Show->SpaceStatus(Court->PC);
			if (Status.bShown) { Court->Record("Prism"); }
			if (Status.bFallback && !bSkip && !Court->Events.Contains("Fallback"))
			{
				UE_LOG(LogTemp, Warning, TEXT("DSKCOURT fallback %s"), *Status.Reason);
				Court->Record("Fallback");
			}
		}
		if (Move=="Execute" && Local>=Marker("Release")) { ReleaseExecution(); }
		if (Local>=Action->DurationMs)
		{
			Skills->Stop(Handle,false);
			CancelMove();
		}
	}
	if (!bEnemy && State.Stun <= 0)
	{
		const FName Next = Buffer.Peek(Clock);
		if (!Next.IsNone() && StartMove(Next)) { Buffer.Clear(); }
	}
}
