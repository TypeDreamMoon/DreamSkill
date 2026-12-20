// Copyright DreamMoon. All Rights Reserved.

#include "DskSandboxBattle.h"
#include "DskSandboxBattleBackend.h"
#include "DreamSkillCombatComponent.h"
#include "DreamSkillComponent.h"
#include "DreamSkillPairParticipant.h"
#include "GameFramework/Character.h"

namespace UE::DreamSkill::Sandbox
{
	void FBattle::Refresh()
	{
		Flights.RemoveAll([](const auto& Shot) { return !Shot.IsValid(); });
		State.Projectiles = Flights.Num();
		for (auto& Unit : State.Units)
		{
			auto& Fighter = Fighters[Unit.Id];
			if (!Unit.Body.IsValid() || !Fighter.Ready()) { continue; }
			Unit.Position = Unit.Body->GetActorLocation();
			const auto Snapshot = Fighter.Host->Snapshot();
			if (Unit.Id == 0) { State.Slot = Snapshot.Slot; }
			if (!Fighter.Pair->IsPaired() || Fighter.Host->IsActiveSkill())
			{
				Unit.Action = Snapshot.Handle.ActionId;
				Unit.ActionMs = Snapshot.LocalMs;
			}
		}
		if (!Fighters.IsEmpty() && Fighters[0].Pair.IsValid() && !Fighters[0].Pair->IsPaired() && !Enemy(0, State.Target))
		{
			SelectNext();
		}
	}

	void FBattle::Input(const FInput& Command)
	{
		if (Fighters.IsEmpty() || !Fighters[0].Ready() || !State.Units[0].Body.IsValid()) { return; }
		const auto& Hero = Fighters[0];
		switch (Command.Command)
		{
		case ECommand::Move:
			Axis = Command.Axis.ContainsNaN() ? FVector::ZeroVector : FVector(Command.Axis, 0.).GetClampedToMaxSize(1.);
			break;
		case ECommand::Target:
			if (!Hero.Pair->IsPaired()) { SelectNext(); Record(TEXT("Target"), 0, State.Target); }
			break;
		case ECommand::ToggleAI:
			State.bAI = !State.bAI;
			Record(TEXT("AI"), 0, State.Target, State.bAI);
			break;
		case ECommand::Skip:
			if (Hero.Host->IsActiveSkill() && !State.bSkipped)
			{
				State.bSkipped = true;
				Hero.Host->InterruptPresentation();
				Record(TEXT("Skip"), 0, State.Target);
			}
			break;
		case ECommand::Cancel: Interrupt(0, false); break;
		case ECommand::Strike: CastSlot(0, Basic.Get(), TEXT("Strike")); break;
		case ECommand::Bolt: CastSlot(0, Basic.Get(), TEXT("Bolt")); break;
		case ECommand::Execute: CastSlot(0, Paired.Get(), TEXT("Execute")); break;
		case ECommand::Ultimate:
			if (Starfall) { CastSlot(0, Starfall.Get(), TEXT("Ultimate")); }
			else { Record(TEXT("Reject"), 0, State.Target, 0, TEXT("Starfall requires DreamStage")); }
			break;
		case ECommand::Draft: CastSlot(0, Working.Get(), Command.Slot.IsNone() ? DraftSlot : Command.Slot); break;
		}
		Refresh();
	}

	void FBattle::CastSlot(int32 Id, UDreamSkillSet* Set, FName Slot)
	{
		const auto& Unit = State.Units[Id];
		auto& Fighter = Fighters[Id];
		const int32 Other = Target(Id);
		auto Reject = [&](FString Reason) { Record(TEXT("Reject"), Id, Other, 0, Slot.ToString() + TEXT(" ") + Reason); };
		if (Unit.HP <= 0 || !Unit.Body.IsValid() || !Fighter.Ready()) { Reject(TEXT("Unavailable")); return; }
		if (Fighter.Host->IsActiveSkill() || Fighter.Pair->IsPaired()) { Reject(TEXT("Busy")); return; }
		if (!Set || !Set->FindSkill(Slot)) { Reject(TEXT("UnknownSlot")); return; }
		FString Error;
		if (!Equip(Id, Set, Error)) { Reject(Error); return; }
		FDreamSkillContext Context;
		Context.HP = Unit.HP;
		Context.MaxHP = Unit.MaxHP;
		if (Enemy(Id, Other))
		{
			const FVector To = State.Units[Other].Body->GetActorLocation() - Unit.Body->GetActorLocation();
			Context.DistanceCm = To.Size();
			Context.TargetKind = TEXT("Enemy");
			Unit.Body->SetActorRotation(To.Rotation());
		}
		Fighter.Backend->NowMs = State.Ms;
		const auto Reply = Fighter.Host->Request(Slot, Context);
		if (!Reply.Committed())
		{
			Reject(Reply.Reason.ToString() + TEXT(" ") + Fighter.Combat->LastError());
			if (Fighter.Host->IsRecovering()) { Fighter.Host->Recover(); }
		}
		else if (!Fighter.Host->IsActiveSkill()) { Record(TEXT("Finish"), Id, Other, 0, Slot.ToString()); }
	}

	void FBattle::Move(int32 Id, FVector Direction, double Distance)
	{
		const auto& Unit = State.Units[Id];
		const auto& Fighter = Fighters[Id];
		if (!Unit.Body.IsValid() || Unit.HP <= 0 || Direction.IsNearlyZero() || !Fighter.Ready() || Fighter.Pair->IsPaired()) { return; }
		auto* Body = Unit.Body.Get();
		if (!Fighter.Host->IsActiveSkill()) { Body->SetActorRotation(Direction.Rotation()); }
		const FVector Start = Body->GetActorLocation();
		FVector Goal = Start + Direction * Distance * Fighter.Host->MoveScale();
		if (Map != EMap::Level)
		{
			Goal.X = FMath::Clamp(Goal.X, -5900., 5900.);
			Goal.Y = FMath::Clamp(Goal.Y, -5900., 5900.);
		}
		FHitResult Hit;
		Body->SetActorLocation(Goal, true, &Hit);
		if (Hit.IsValidBlockingHit())
		{
			const FVector Remaining = (Goal - Start) * (1. - Hit.Time);
			Body->AddActorWorldOffset(FVector::VectorPlaneProject(Remaining, Hit.Normal.GetSafeNormal2D()), true);
		}
	}

	void FBattle::UpdateAI(int32 Id, int32 DeltaMs)
	{
		auto& Fighter = Fighters[Id];
		const auto& Unit = State.Units[Id];
		if (!State.bAI || Unit.HP <= 0 || !Unit.Body.IsValid() || !Fighter.Ready() || !Enemy(Id, 0) ||
			Fighter.Host->IsActiveSkill() || Fighter.Pair->IsPaired()) { return; }
		const FVector Here = Unit.Body->GetActorLocation();
		const FVector Goal = State.Units[0].Body->GetActorLocation();
		const FVector To = Goal - Here;
		// Both approaches use the same 32 cm capsule clearance as Move. Reach a
		// corner, cross outside the end cap, then turn toward the player.
		const double Across = FMath::Sign(Goal.X - 300.);
		const bool bDetour = Map == EMap::Barricade && Across != 0. && (Here.X - 300.) * Across < 54. &&
			(Goal.X - 300.) * Across > 52. && (FMath::Abs(Here.Y) < 236. || FMath::Abs(Goal.Y) < 236. || Goal.Y * Here.Y < 0.);
		if (To.Size2D() > 160. || bDetour)
		{
			FVector Waypoint = Goal;
			if (bDetour)
			{
				const double Side = Here.Y == 0. ? (Id == 2 ? -1. : 1.) : FMath::Sign(Here.Y);
				Waypoint = FVector(300. + Across * (FMath::Abs(Here.Y) < 236. ? -75. : 75.), Side * 260., Here.Z);
			}
			Move(Id, (Waypoint - Here).GetSafeNormal2D(), DeltaMs * .195);
		}
		else if (State.Ms >= Fighter.NextAttackMs)
		{
			CastSlot(Id, Basic.Get(), TEXT("Strike"));
			Fighter.NextAttackMs = State.Ms + 1200;
		}
	}

	void FBattle::Advance(int32 Id, int32 DeltaMs)
	{
		auto& Fighter = Fighters[Id];
		if (!Fighter.Ready() || !Fighter.Host->IsActiveSkill() || !Fighter.Set) { return; }
		auto* Host = Fighter.Host.Get();
		const auto Snapshot = Host->Snapshot();
		const auto* Skill = Fighter.Set->FindSkill(Snapshot.Slot);
		const auto* Action = Skill ? Skill->FindAction(Snapshot.Handle.ActionId) : nullptr;
		if (!Action) { Interrupt(Id, true); return; }
		const int32 Next = Snapshot.LocalMs + FMath::Min(DeltaMs, Action->DurationMs - Snapshot.LocalMs);
		if (!Host->AdvanceTo(Snapshot.Handle, Next))
		{
			Record(TEXT("Fault"), Id, Target(Id), Next, Fighter.Combat->LastError());
			Interrupt(Id, true);
			return;
		}
		if (Next == Action->DurationMs && Host->Stop(Snapshot.Handle, false))
		{
			Record(TEXT("Finish"), Id, Target(Id), Next, Snapshot.Slot.ToString());
		}
	}

	void FBattle::Step(int32 DeltaMs)
	{
		if (Fighters.IsEmpty() || DeltaMs <= 0 || State.Ms > MAX_int32 - DeltaMs) { return; }
		State.Ms += DeltaMs;
		Move(0, Axis, DeltaMs * .42);
		// Only previously launched projectiles own this interval. A launch at the end of
		// the step starts flying on the next step, even if the action is cancelled meanwhile.
		for (const auto& Shot : Flights)
		{
			if (Shot.IsValid()) { Shot->AdvanceFlight(DeltaMs * .001); }
		}
		for (int32 Id = 0; Id < Fighters.Num(); ++Id)
		{
			// Interrupting a receiver also stops the initiator's host.
			auto* Host = Fighters[Id].Host.Get();
			if (Host && Host->IsRecovering()) { Host->Recover(); }
			Advance(Id, DeltaMs);
		}
		for (int32 Id = 1; Id < Fighters.Num(); ++Id) { UpdateAI(Id, DeltaMs); }
		Refresh();
	}
}
