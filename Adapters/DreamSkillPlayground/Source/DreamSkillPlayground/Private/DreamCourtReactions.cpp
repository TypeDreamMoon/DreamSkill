// Copyright DreamMoon. All Rights Reserved.

#include "DreamCourt.h"
#include "DreamSkillCombatComponent.h"
#include "DreamCourtSound.h"
#include "DreamSkillComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

void ADreamCourtFighter::ResetRound(FVector At)
{
	CancelMove();
	GetMesh()->bPauseAnims = false;
	GetMesh()->GetAnimInstance()->Montage_Stop(0);
	auto* Motor = GetCharacterMovement();
	Motor->StopMovementImmediately();
	Motor->ClearAccumulatedForces();
	Motor->MaxWalkSpeed = bEnemy ? 268 : 520;
	Motor->SetMovementMode(MOVE_Walking);
	SetActorLocationAndRotation(At, FRotator(0,bEnemy?180:0,0), false,nullptr,ETeleportType::TeleportPhysics);
	CustomTimeDilation = 1;
	ReadyAt.Reset();
	Buffer.Clear();
	State = {};
	MaxHP = State.Health = bEnemy ? 640.f : 145.f;
	State.MaxPoise = State.Poise = bEnemy ? 110.f : 0.f;
	Energy = 100;
	Phase = 1;
	Clock = Knockdown = HitFlash = 0;
	bDeathPose = bStaggerPending = bCaught = bAirSpent = false;
	PowerScale = 1;
}

bool ADreamCourtFighter::ReadyToFinish() const
{
	return bEnemy && !bCaught && State.Health>0 && (State.Broken>0 || State.Health<=MaxHP*.23f) &&
		Partner && GetDistanceTo(Partner)<213 && !GetCharacterMovement()->IsFalling() &&
		!Partner->GetCharacterMovement()->IsFalling();
}

void ADreamCourtFighter::React(FName Pose)
{
	auto* Anim = GetMesh()->GetAnimInstance();
	if (Anim && Poses.Contains(Pose))
	{
		auto* Montage = Anim->PlaySlotAnimationAsDynamicMontage(Poses[Pose],TEXT("DefaultSlot"),.045f,.13f,1.f,1);
		if (Pose=="Dead" && Montage) { Montage->bEnableAutoBlendOut = false; }
	}
}

void ADreamCourtFighter::StartExecution()
{
	Partner->CancelMove();
	Partner->bCaught = true;
	Partner->GetCharacterMovement()->StopMovementImmediately();
	GetCharacterMovement()->StopMovementImmediately();
	Face(Partner);
	Partner->Face(this);
	BindStart = GetActorLocation();
	BindGoal = Partner->GetActorLocation() - GetActorForwardVector()*122.;
	BindGoal.Z = BindStart.Z;
	Partner->React("Hurt");
	Court->Signal(TEXT("FINAL WORD"));
}

void ADreamCourtFighter::ReleaseExecution()
{
	if (!Partner || !Partner->bCaught) { return; }
	Partner->bCaught = false;
	Court->Record("Released");
}

bool ADreamCourtFighter::Impact(const FDreamSkillImpact& Contact)
{
	using namespace UE::DreamSkill;
	if (!Partner || Contact.Target.Get()!=Partner || Contact.Handle!=Skills->Current()) { return false; }
	auto& Victim = *Partner;
	const FVector Axis = (Victim.GetActorLocation()-GetActorLocation()).GetSafeNormal2D();
	const bool InAir = Victim.GetCharacterMovement()->IsFalling();
	const bool Big = Move=="Heavy" || Move=="Ultimate" || Move=="Counter" || Move=="Execute";
	FContactSpec Hit;
	Hit.Damage = Contact.Power * (bEnemy && Phase==2 ? 1.25f : !bEnemy && Move=="Heavy" ? PowerScale : 1.f);
	Hit.PoiseDamage = Move=="Rise" ? 115 : Big ? 60 : bLance ? 19 : 24;
	Hit.FreezeSeconds = Big ? .083f : .042f;
	Hit.PushSpeed = Big ? 410 : 115;
	Hit.StunSeconds = Big ? .43f : .19f;
	if (Move=="Rise") { Hit.LaunchSpeed = 735; Hit.StunSeconds = .82f; }
	else if (Move=="Air") { Hit.LaunchSpeed = -680; }
	else if (InAir) { Hit.LaunchSpeed = 280; }
	if (Move=="Execute") { Hit.PushSpeed = 0; Hit.StunSeconds = .48f; }
	auto Result = Victim.State.Receive(Hit,Axis,InAir);
	State.Freeze = FMath::Max(State.Freeze,Result.AttackerStop);
	if (Result.Result==EContactResult::Perfect || Result.Result==EContactResult::Parried)
	{
		const bool Parry = Result.Result==EContactResult::Parried;
		Victim.Energy = FMath::Min(100.f,Victim.Energy+25);
		UDreamCourtSound::Strike(this,.63f,true);
		if (Parry) { State.Stun=.68f; bStaggerPending=true; }
		Court->Signal(Parry ? TEXT("PARRY   /   LMB to counter") : TEXT("PERFECT   /   LMB to counter"), .68f);
		Court->Record(Parry ? "Parry" : "Perfect");
		return false;
	}
	if (!Result.Confirmed()) { return false; }
	bConfirmed = true;
	Victim.HitFlash = .23f;
	UDreamCourtSound::Strike(this,Big?.92f:.39f,false);
	if (Victim.State.Health>0 && !Victim.bCaught && (Victim.State.Stun>0 || Result.Result==EContactResult::Break))
	{
		Victim.bStaggerPending = true;
		if (!Result.Impulse.IsNearlyZero()) { Victim.LaunchCharacter(Result.Impulse,true,true); }
	}
	if (!bEnemy)
	{
		if (Move!="Ultimate") { Energy = FMath::Min(100.f,Energy+(bLance?15:11)); }
		++Court->Hits;
		Court->Best = FMath::Max(Court->Best,Court->Hits);
		Court->Chain = 2.3f;
		Court->Record(Move=="Ultimate"?"NovaHit":Move=="Execute"?"ExecutionHit":"Hit");
		if (Move=="Rise" && Result.Impulse.Z>0) { Court->Record("Lift"); }
	}
	else { Court->Record("Hurt"); }
	if (Result.Result==EContactResult::Break) { Court->Record("Break"); }
	Court->Signal(Result.Result==EContactResult::Break ? TEXT("BREAK   /   C to execute") :
		FString::Printf(TEXT("%s   %d"),bEnemy?TEXT("HIT"):TEXT("STRIKE"),FMath::RoundToInt(Result.Damage)),Big?.88f:.4f);
	return true;
}
