// Copyright DreamMoon. All Rights Reserved.

#include "DskSandboxBattle.h"
#include "DskSandboxBattleBackend.h"
#include "DskPublish.h"
#include "DreamSkillCombatComponent.h"
#include "DreamSkillComponent.h"
#include "DreamSkillPairParticipant.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Sandbox
{
	static bool LoadExample(const FString& Root, const FString& Name, TStrongObjectPtr<UDreamSkillSet>& Out, FString& Error)
	{
		Compiler::FCompiledSet Data;
		TArray<Compiler::FIssue> Issues;
		UDreamSkillSet* Set = nullptr;
		if (!Compiler::CompileSet(Root / Name / (Name + TEXT(".dsks")), Data, Issues) ||
			!Compiler::PublishSet(Data, TEXT("/Game/DreamSkillSandbox"), false, Set, Issues) || !Set)
		{
			Error = Name + TEXT(" ") + (Issues.IsEmpty() ? TEXT("Compile failed") : Issues[0].Diagnostic.Message);
			return false;
		}
		// PublishSet(false) returns a fresh transient preview. Never edit the workspace asset.
		Set->Backend = TEXT("Sandbox");
		Out.Reset(Set);
		return true;
	}

	FBattle::FBattle() = default;
	FBattle::~FBattle() { Shutdown(); }

	bool FBattle::FFighter::Ready() const
	{
		return Host.IsValid() && Combat.IsValid() && Pair.IsValid() && Backend.IsValid();
	}

	bool FBattle::Initialize(UWorld& World, const FConfig& Config, UDreamSkillSet* Draft, FString& Error)
	{
		Shutdown();
		Error.Reset();
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (!Plugin || !World.GetPhysicsScene() || World.GetNetMode() == NM_Client || World.bIsTearingDown)
		{
			Error = TEXT("DreamSkill sandbox requires an authoritative physics world.");
			return false;
		}
		const FString Root = Plugin->GetBaseDir() / TEXT("Examples");
		if (!LoadExample(Root, TEXT("Sandbox"), Basic, Error) ||
			!LoadExample(Root, TEXT("Paired"), Paired, Error)) { Shutdown(); return false; }
#if DSK_WITH_STAGE
		if (!LoadExample(Root, TEXT("Starfall"), Starfall, Error)) { Shutdown(); return false; }
#endif
		// Retain the original example and expose its Moon slot under the sandbox command name.
		auto* Moon = Paired->Skills.FindRef(TEXT("Moon")).Get();
		if (!Moon) { Error = TEXT("Paired.Moon unavailable."); Shutdown(); return false; }
		Paired->Skills.Add(TEXT("Execute"), Moon);
		if (IsValid(Draft))
		{
			Working.Reset(DuplicateObject<UDreamSkillSet>(Draft, GetTransientPackage()));
			if (!Working.IsValid() || !Working->Validate(Error)) { Shutdown(); return false; }
			Working->Backend = TEXT("Sandbox");
			DraftSlot = Config.DraftSlot;
		}
		Map = Config.Map;
		State.bAI = Config.bAI;
		Leases = MakeShared<FDreamSkillLeaseTable>();
		const int32 Count = FMath::Clamp(Config.Enemies, 1, 3) + 1;
		for (int32 Id = 0; Id < Count; ++Id)
		{
			if (!Spawn(World, Config, Id, Error)) { Shutdown(); return false; }
		}
		Refresh();
		return true;
	}

	bool FBattle::Spawn(UWorld& World, const FConfig& Config, int32 Id, FString& Error)
	{
		const double X = Id == 0 ? 0. : FMath::Max(68, Config.Distance);
		FVector Point(X, Id == 2 ? -160. : Id == 3 ? 160. : 0., 90.);
		if (Map == EMap::Barricade && FMath::Abs(X - 300.) < 54.) { Point.X = 355.; }
		FActorSpawnParameters Params;
		// Equal-time contacts are sorted by object path. Put the stable unit ID
		// before any engine-added suffix so replay order survives world recreation.
		Params.Name = FName(*FString::Printf(TEXT("DreamSkillFighter%d"), Id));
		Params.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
		Params.ObjectFlags |= RF_Transient;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		auto* Body = World.SpawnActor<ACharacter>(Point, FRotator(0., Id ? 180. : 0., 0.), Params);
		if (!Body) { Error = TEXT("Failed to spawn sandbox character."); return false; }
		auto& Unit = State.Units.AddDefaulted_GetRef();
		Unit.Id = Id;
		Unit.Team = !Id || (Id == 1 && Config.bFriendly) ? 0 : 1;
		Unit.HP = Unit.MaxHP = FMath::Max(1, Id == 0 ? Config.HeroHP : Config.EnemyHP);
		Unit.Body = Body;
		Unit.Position = Point;
		auto* Capsule = Body->GetCapsuleComponent();
		Capsule->SetCapsuleSize(32.f, 88.f);
		Capsule->SetGenerateOverlapEvents(false);
		Capsule->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Capsule->SetCollisionObjectType(ECC_Pawn);
		Capsule->SetCollisionResponseToAllChannels(ECR_Ignore);
		for (const auto Channel : { ECC_Pawn, ECC_WorldStatic, ECC_WorldDynamic })
		{
			Capsule->SetCollisionResponseToChannel(Channel, ECR_Block);
		}
		Body->GetMesh()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Body->GetCharacterMovement()->DisableMovement();
		Body->GetCharacterMovement()->SetComponentTickEnabled(false);
		auto& Fighter = Fighters.AddDefaulted_GetRef();
		Fighter.Host = NewObject<UDreamSkillComponent>(Body);
		Fighter.Host->bAutoAdvance = false;
		Fighter.Host->RegisterComponent();
		Fighter.Combat = NewObject<UDreamSkillCombatComponent>(Body);
		Fighter.Combat->RegisterComponent();
		Fighter.Pair = NewObject<UDreamSkillPairParticipant>(Body);
		Fighter.Pair->RegisterComponent();
		Fighter.Backend.Reset(NewObject<UDskSandboxBattleBackend>(Fighter.Host.Get()));
		Fighter.NextAttackMs = 450 + Id * 240;
		BindCombat(Id);
		BindPair(Id);
		Fighter.Host->OnMarker.AddLambda([this, Id](FDreamSkillActionHandle, FName Marker, int32 Ms)
		{
			Record(TEXT("Marker"), Id, Target(Id), Ms, Marker.ToString());
		});
		Fighter.Host->OnStarted.AddLambda([this, Id](FDreamSkillActionHandle Handle)
		{
			if (!Id) { State.bSkipped = false; }
			Record(TEXT("Start"), Id, Target(Id), 0, Fighters[Id].Host->ActiveSlot().ToString() + TEXT(".") + Handle.ActionId.ToString());
		});
		return Equip(Id, Basic.Get(), Error);
	}

	bool FBattle::Equip(int32 Id, UDreamSkillSet* Set, FString& Error)
	{
		auto& Fighter = Fighters[Id];
		if (Set == Fighter.Set && Set) { return true; }
		auto* Host = Fighter.Host.Get();
		if (!Set || !Fighter.Ready() || Host->IsActiveSkill()) { Error = TEXT("Unavailable"); return false; }
		Host->Unequip();
		Fighter.Set = nullptr;
		if (!Host->Equip(Set, Fighter.Backend.Get(), Error)) { return false; }
		if (!Fighter.Combat->Bind(Host) || !Host->BindRoles([this, Id](const FDreamSkillActionHandle&,
			const FDreamSkillRoleDeclaration& Role, TArray<FDreamSkillRoleValue>& Values, FString&)
		{
			auto Add = [&](int32 Other)
			{
				auto& Value = Values.AddDefaulted_GetRef();
				Value.Id = uint64(Other) + 2;
				Value.Object = State.Units[Other].Body.Get();
			};
			if (Role.Source == TEXT("Target") && Enemy(Id, Target(Id))) { Add(Target(Id)); return true; }
			if (Role.Source != TEXT("Enemies") || Role.Kind != EDreamSkillRoleKind::Collection) { return false; }
			for (const auto& Unit : State.Units)
			{
				if (Values.Num() < Role.MaxCount && Enemy(Id, Unit.Id)) { Add(Unit.Id); }
			}
			return true;
		}, Leases))
		{
			Error = TEXT("Failed to bind combat or roles.");
			return false;
		}
		Fighter.Set = Set;
		return true;
	}

	void FBattle::Shutdown()
	{
		for (auto& Shot : Flights) { if (Shot.IsValid()) { Shot->Destroy(); } }
		Flights.Reset();
		for (auto& Fighter : Fighters)
		{
			if (Fighter.Host.IsValid()) { Fighter.Host->Unequip(); }
		}
		for (auto& Unit : State.Units) { if (Unit.Body.IsValid()) { Unit.Body->Destroy(); } }
		Fighters.Reset();
		Leases.Reset();
		Basic.Reset();
		Paired.Reset();
		Starfall.Reset();
		Working.Reset();
		DraftSlot = NAME_None;
		Axis = FVector::ZeroVector;
		State = {};
		History.Reset();
	}

	UDreamSkillSet* FBattle::ActiveSet() const
	{
		return !Fighters.IsEmpty() && !State.Slot.IsNone() ? Fighters[0].Set : nullptr;
	}

	void FBattle::Record(FName Kind, int32 Id, int32 Other, int32 Value, FString Detail)
	{
		History.Add(FEvent{State.Ms, Kind, Id, Other, Value, MoveTemp(Detail)});
	}

	int32 FBattle::Find(const AActor* Body) const
	{
		return Body ? State.Units.IndexOfByPredicate([Body](const FUnit& Unit) { return Unit.Body.Get() == Body; }) : INDEX_NONE;
	}

	bool FBattle::Enemy(int32 Id, int32 Other) const
	{
		return State.Units.IsValidIndex(Id) && State.Units.IsValidIndex(Other) &&
			State.Units[Id].Team != State.Units[Other].Team && State.Units[Other].HP > 0 &&
			State.Units[Other].Body.IsValid() && Fighters[Other].Ready();
	}

	int32 FBattle::Target(int32 Id) const { return Id ? 0 : State.Target; }

	void FBattle::SelectNext()
	{
		const int32 Count = State.Units.Num();
		for (int32 Offset = 1; Offset <= Count; ++Offset)
		{
			const int32 Other = (State.Target + Offset) % Count;
			if (Enemy(0, Other)) { State.Target = Other; return; }
		}
		State.Target = INDEX_NONE;
	}
}
