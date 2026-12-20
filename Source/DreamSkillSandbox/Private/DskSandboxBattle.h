// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillSandboxTypes.h"
#include "UObject/StrongObjectPtr.h"

class ADreamSkillProjectileActor;
class UDskSandboxBattleBackend;
class UDreamSkillCombatComponent;
class UDreamSkillComponent;
class UDreamSkillPairParticipant;
class FDreamSkillLeaseTable;

namespace UE::DreamSkill::Sandbox
{
	/** Single authority for the isolated world. Only Step advances gameplay. */
	class FBattle final
	{
	public:
		FBattle();
		~FBattle();
		FBattle(const FBattle&) = delete;
		FBattle& operator=(const FBattle&) = delete;
		bool Initialize(UWorld& World, const FConfig& Config, UDreamSkillSet* Draft, FString& Error);
		void Shutdown();
		void Input(const FInput& Command);
		void Step(int32 DeltaMs);
		const FFrame& Frame() const { return State; }
		const TArray<FEvent>& Events() const { return History; }
		UDreamSkillSet* ActiveSet() const;

	private:
		struct FFighter
		{
			TWeakObjectPtr<UDreamSkillComponent> Host;
			TWeakObjectPtr<UDreamSkillCombatComponent> Combat;
			TWeakObjectPtr<UDreamSkillPairParticipant> Pair;
			TStrongObjectPtr<UDskSandboxBattleBackend> Backend;
			UDreamSkillSet* Set = nullptr;
			int32 NextAttackMs = 0;
			bool Ready() const;
		};
		TArray<FFighter> Fighters;
		TArray<TWeakObjectPtr<ADreamSkillProjectileActor>> Flights;
		TStrongObjectPtr<UDreamSkillSet> Basic, Paired, Starfall, Working;
		TSharedPtr<FDreamSkillLeaseTable> Leases;
		FFrame State;
		TArray<FEvent> History;
		FName DraftSlot;
		FVector Axis = FVector::ZeroVector;
		EMap Map = EMap::Court;

		bool Spawn(UWorld& World, const FConfig& Config, int32 Id, FString& Error);
		bool Equip(int32 Id, UDreamSkillSet* Set, FString& Error);
		void BindCombat(int32 Id);
		void BindPair(int32 Id);
		bool Enemy(int32 Id, int32 Other) const;
		int32 Find(const AActor* Body) const;
		int32 Target(int32 Id) const;
		void SelectNext();
		void Refresh();
		void Move(int32 Id, FVector Direction, double Distance);
		void UpdateAI(int32 Id, int32 DeltaMs);
		void CastSlot(int32 Id, UDreamSkillSet* Set, FName Slot);
		void Advance(int32 Id, int32 DeltaMs);
		void Interrupt(int32 Id, bool bForce);
		bool Damage(int32 Id, int32 Victim, int32 Amount, FName Skill, bool bExecution = false);
		void Record(FName Kind, int32 Id, int32 Other, int32 Value = 0, FString Detail = {});
	};
}
