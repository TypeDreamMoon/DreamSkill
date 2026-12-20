// Copyright DreamMoon. All Rights Reserved.

#include "DskSandboxBattle.h"
#include "DreamSkillCombatComponent.h"
#include "DreamSkillComponent.h"
#include "DreamSkillPairParticipant.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Character.h"

namespace UE::DreamSkill::Sandbox
{
	static bool ReadAnchor(ACharacter* Body, FName Name, FTransform& Out)
	{
		if (!Body) { return false; }
		if (Name.IsNone() || Name == TEXT("Self")) { Out = Body->GetActorTransform(); return true; }
		// GuardStrike's virtual weapon socket sits 90 cm in front of the capsule.
		if (Name == TEXT("StrikeCenter"))
		{
			Out = Body->GetActorTransform();
			Out.AddToTranslation(Body->GetActorForwardVector() * 90.);
			return true;
		}
		auto* Mesh = Body->GetMesh();
		if (!Mesh || !Mesh->DoesSocketExist(Name)) { return false; }
		Out = Mesh->GetSocketTransform(Name);
		return true;
	}

	void FBattle::BindCombat(int32 Id)
	{
		auto* Driver = Fighters[Id].Combat.Get();
		Driver->bManualProjectiles = true;
		Driver->bCheckVisibility = true;
		Driver->Capture = [this, Id](const FDreamSkillRequest& Request, int64, TMap<FName, float>& Snapshot)
		{
			Snapshot.Add(TEXT("Attack"), Id ? 10.f : 20.f);
			const auto& Unit = State.Units[Id];
			Snapshot.Add(TEXT("HP"), Unit.HP);
			Snapshot.Add(TEXT("MaxHP"), Unit.MaxHP);
			// PoseAt bypasses combat's default socket validation. Reject missing bindings before payment.
			for (const auto& Event : Request.Action()->HitEvents)
			{
				const auto* Hit = Request.Definition->FindHit(Event.Hit);
				if (!Hit) { return false; }
				FTransform Temp;
				if (Hit->Shape == EDreamSkillHitShape::SocketSweep)
				{
					if (!ReadAnchor(Unit.Body.Get(), Hit->From, Temp) || !ReadAnchor(Unit.Body.Get(), Hit->To, Temp)) { return false; }
				}
				else if (!ReadAnchor(Unit.Body.Get(), Hit->Socket.IsNone() ? Hit->Origin : Hit->Socket, Temp)) { return false; }
			}
			return true;
		};
		Driver->PoseAt = [Body = State.Units[Id].Body](FName Socket, double, FTransform& Out)
		{
			return ReadAnchor(Body.Get(), Socket, Out);
		};
		Driver->CanTarget = [this, Id](FName Filter, AActor& Other)
		{
			return (Filter.IsNone() || Filter == TEXT("Enemy")) && Enemy(Id, Find(&Other));
		};
		Driver->TargetId = [this](AActor& Other) { return uint64(Find(&Other) + 1); };
		Driver->Aim = [this, Id](FName Socket, FName Aim, double, FVector& Origin, FVector& Direction)
		{
			auto* Body = State.Units[Id].Body.Get();
			FTransform Anchor;
			if (!ReadAnchor(Body, Socket, Anchor)) { return false; }
			Origin = Anchor.GetLocation();
			const int32 Other = Target(Id);
			Direction = Aim != TEXT("Forward") && Enemy(Id, Other)
				? (State.Units[Other].Body->GetActorLocation() - Origin).GetSafeNormal() : Body->GetActorForwardVector();
			return !Direction.IsNearlyZero();
		};
		Driver->ApplyEffect = [this, Id](const FDreamSkillImpact& Impact)
		{
			// Hosts own effect policy. Positive numeric offensive powers spend HP only on a confirmed collision.
			if (!FMath::IsFinite(Impact.Power) || Impact.Power <= 0.f) { return false; }
			return Damage(Id, Find(Impact.Target.Get()), FMath::RoundToInt(FMath::Min(Impact.Power, 9999.f)), Impact.Skill);
		};
		Driver->OnProjectile.AddLambda([this, Id](ADreamSkillProjectileActor* Shot)
		{
			if (!IsValid(Shot)) { return; }
			Flights.Add(Shot);
			Record(TEXT("Launch"), Id, Target(Id), 0, Shot->GetLaunch().Definition.Id.ToString());
			Shot->OnFinished.AddLambda([this, Id](const FDreamSkillProjectileLaunch& Launch, EDreamSkillProjectileEnd End)
			{
				if (End == EDreamSkillProjectileEnd::Blocked)
				{
					Record(TEXT("Blocked"), Id, INDEX_NONE, 0, Launch.Definition.Id.ToString());
				}
			});
		});
	}

	void FBattle::BindPair(int32 Id)
	{
		auto* Pair = Fighters[Id].Pair.Get();
		Pair->CanJoin = [this, Id](const FDreamSkillPairFrame& Sample)
		{
			const int32 Source = Find(Sample.Initiator.Get());
			return State.Units[Id].HP > 0 && Enemy(Source, Find(Sample.Receiver.Get()));
		};
		Pair->Effects.FindOrAdd(TEXT("Execution")).Apply = [this, Id](const FDreamSkillPairFrame& Sample) -> FName
		{
			return Damage(Find(Sample.Initiator.Get()), Id, State.Units[Id].HP, Sample.Effect, true)
				? FName(TEXT("Defeated")) : NAME_None;
		};
		Pair->OnControl.AddLambda([this, Id](const FDreamSkillPairFrame& Sample, bool bLocked)
		{
			auto& Unit = State.Units[Id];
			if (!Unit.Body.IsValid() || Sample.Receiver.Get() != Unit.Body.Get()) { return; }
			if (bLocked)
			{
				// The receiver gives up its own attack when the pair actually acquires both participants.
				auto* Host = Fighters[Id].Host.Get();
				if (Host && Host->IsActiveSkill() && Host->Stop(Host->Current()))
				{
					Record(TEXT("Interrupt"), Id, Target(Id));
					Host->Recover();
				}
				Unit.Action = Sample.ReceiverPose;
			}
			else
			{
				Unit.Action = NAME_None;
				Unit.ActionMs = 0;
				if (Unit.HP == 0) { Unit.Body->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision); }
			}
		});
		Pair->OnSample.AddLambda([this, Id](const FDreamSkillPairFrame& Sample)
		{
			auto& Unit = State.Units[Id];
			if (Sample.Receiver.Get() == Unit.Body.Get()) { Unit.ActionMs = Sample.ReceiverMs; }
		});
	}

	void FBattle::Interrupt(int32 Id, bool bForce)
	{
		auto& Fighter = Fighters[Id];
		if (!Fighter.Ready()) { return; }
		auto* Host = Fighter.Host.Get();
		auto* Pair = Fighter.Pair.Get();
		const auto Ticket = Pair->TicketForPair();
		const bool bStopped = Pair->IsPaired() ? (bForce ? Pair->Disconnect(Ticket) : Pair->Interrupt(Ticket))
			: Host->IsActiveSkill() && Host->Stop(Host->Current());
		if (bStopped) { Record(TEXT("Interrupt"), Id, Target(Id)); }
		if (Host->IsRecovering()) { Host->Recover(); }
	}

	bool FBattle::Damage(int32 Id, int32 Victim, int32 Amount, FName Skill, bool bExecution)
	{
		if (Amount <= 0 || !Enemy(Id, Victim)) { return false; }
		auto& Unit = State.Units[Victim];
		auto& Fighter = Fighters[Victim];
		Amount = FMath::Min(Unit.HP, Amount);
		Unit.HP -= Amount;
		Record(TEXT("Hit"), Id, Victim, Amount, Skill.ToString());
		if (!bExecution && (Unit.HP == 0 || !Fighter.Combat->ImmuneToStagger(Fighter.Host->Snapshot().LocalMs)))
		{
			Interrupt(Victim, Unit.HP == 0);
		}
		if (Unit.HP == 0)
		{
			Record(TEXT("Death"), Id, Victim, 0, Skill.ToString());
			// Do not invalidate the execution's motion solver until its Release marker.
			if (!Fighter.Pair->IsPaired()) { Unit.Body->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision); }
			for (auto& Shot : Flights)
			{
				if (Shot.IsValid() && Shot->GetOwner() == Unit.Body.Get()) { Shot->Destroy(); }
			}
		}
		return true;
	}
}
