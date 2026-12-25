// Copyright DreamMoon. All Rights Reserved.

#include "DskPairWireProbe.h"
#include "DskTestExamples.h"
#include "DreamSkillComponent.h"
#include "DreamSkillLeases.h"
#include "DreamSkillMinimalBackend.h"
#include "DreamSkillPairParticipant.h"
#include "DskPublish.h"
#include "Components/CapsuleComponent.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Tests::PairWire
{
	static bool Enabled()
	{
		const TCHAR* Args = FCommandLine::Get();
		FString Address;
		return !GIsEditor && !IsRunningCommandlet() && FParse::Param(Args, TEXT("DreamSkillPairWire"))
			&& FParse::Value(Args, TEXT("MULTIHOME="), Address) && Address == TEXT("127.0.0.1");
	}

	static bool Loopback(UNetConnection* Connection)
	{
		return Connection && Connection->LowLevelGetRemoteAddress(false) == TEXT("127.0.0.1");
	}
}

void ADskPairWirePawn::BeginPlay()
{
	Super::BeginPlay();
	if (GetNetMode() == NM_Client && IsRunningGame() && UE::DreamSkill::Tests::PairWire::Enabled())
	{
		JoinedAt = FPlatformTime::Seconds();
		SetActorTickEnabled(true);
	}
}

void ADskPairWirePawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (JoinedAt == 0.) { return; }
	const double Age = FPlatformTime::Seconds() - JoinedAt;
	if (Age > 20.)
	{
		JoinedAt = 0.;
		UE_LOG(LogTemp, Error, TEXT("PAIRWIRE FAIL client possession timeout"));
		FPlatformMisc::RequestExitWithStatus(false, 1);
		return;
	}
	if (Age < 0.5 || !IsLocallyControlled() || !IsPlayerControlled() || GetLocalRole() != ROLE_AutonomousProxy) { return; }
	auto* Driver = GetWorld()->GetNetDriver();
	auto* Connection = Driver ? Driver->ServerConnection.Get() : nullptr;
	if (!UE::DreamSkill::Tests::PairWire::Loopback(Connection)) { return; }
	JoinedAt = 0.;
	UE_LOG(LogTemp, Display, TEXT("PAIRWIRE CLIENT EXIT owned=1 loopback=1"));
	// Submit a real control-channel close. No RPC requests cancellation or releases a lease.
	Connection->Close();
	FPlatformMisc::RequestExit(false);
}

void ADskPairWirePawn::EndPlay(const EEndPlayReason::Type Reason)
{
	if (GetNetMode() == NM_DedicatedServer && UE::DreamSkill::Tests::PairWire::Enabled())
	{
		UE_LOG(LogTemp, Display, TEXT("PAIRWIRE SERVER PAWN_END reason=%d"), int32(Reason));
	}
	Super::EndPlay(Reason);
}

ADskPairWireMode::ADskPairWireMode(const FObjectInitializer& Init) : Super(Init)
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
}

void ADskPairWireMode::BeginPlay()
{
	Super::BeginPlay();
	if (GetNetMode() != NM_DedicatedServer || !UE::DreamSkill::Tests::PairWire::Enabled()) { return; }
	bStartPlayersAsSpectators = true;
	bAfterCommit = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillPairWireAfterCommit"));
	Deadline = FPlatformTime::Seconds() + 60.;
	SetActorTickEnabled(true);
	UE_LOG(LogTemp, Display, TEXT("PAIRWIRE SERVER READY afterCommit=%d"), int32(bAfterCommit));
}

void ADskPairWireMode::FailProbe(const TCHAR* Reason)
{
	SetActorTickEnabled(false);
	UE_LOG(LogTemp, Error, TEXT("PAIRWIRE FAIL server %s armed=%d logout=%d damage=%d restores=%d leases=%d"),
		Reason, int32(bArmed), int32(LoggedOutAt > 0.), DamageEvents, Restores, Leases ? Leases->Num() : -1);
	FPlatformMisc::RequestExitWithStatus(false, 1);
}

void ADskPairWireMode::PostLogin(APlayerController* NewPlayer)
{
	Super::PostLogin(NewPlayer);
	if (!Deadline) { return; }
	if (Peer || !NewPlayer || NewPlayer->IsLocalPlayerController() ||
		!UE::DreamSkill::Tests::PairWire::Loopback(NewPlayer->GetNetConnection()))
	{
		FailProbe(TEXT("expected a single loopback peer"));
		return;
	}
	Peer = NewPlayer;
	bArmed = Arm(NewPlayer);
	if (!bArmed) { FailProbe(TEXT("pair setup or initial ownership")); return; }
	UE_LOG(LogTemp, Display, TEXT("PAIRWIRE SERVER ARMED timeMs=%d owned=1 leases=2 damage=%d"), HeldAtMs, DamageEvents);
}

bool ADskPairWireMode::Arm(APlayerController* Player)
{
	using namespace UE::DreamSkill;
	Compiler::FCompiledSet Compiled;
	TArray<Compiler::FIssue> Issues;
	UDreamSkillSet* Set = nullptr;
	const FString Path = UE::DreamSkill::Tests::ExampleRoot() / TEXT("Paired/Paired.dsks");
	if (!Compiler::CompileSet(Path, Compiled, Issues) ||
		!Compiler::PublishSet(Compiled, TEXT("/Game/PairWireProbe"), false, Set, Issues)) { return false; }

	auto* Body = GetWorld()->SpawnActor<ACharacter>(FVector(0, 0, 200), FRotator::ZeroRotator);
	auto* Target = GetWorld()->SpawnActor<ADskPairWirePawn>(FVector(170, 0, 200), FRotator(0, 180, 0));
	if (!Body || !Target) { return false; }
	Receiver = Target;
	Player->Possess(Target);
	if (Player->GetPawn() != Target || Target->GetController() != Player || !Target->GetIsReplicated()) { return false; }
	auto Endpoint = [](ACharacter* Actor)
	{
		Actor->GetCapsuleComponent()->SetCapsuleSize(30.f, 88.f);
		Actor->GetCharacterMovement()->SetMovementMode(MOVE_Flying);
		auto* Result = NewObject<UDreamSkillPairParticipant>(Actor);
		Result->RegisterComponent();
		return Result;
	};
	Hero = Endpoint(Body);
	auto* Partner = Endpoint(Target);
	Hero->OnControl.AddWeakLambda(this, [this](const FDreamSkillPairFrame&, bool bLock)
	{
		if (bLock) { ++Locks; }
		else { ++Restores; }
	});
	Partner->Effects.FindOrAdd(TEXT("Execution")).Apply = [this](const FDreamSkillPairFrame&) -> FName
	{
		++DamageEvents;
		return TEXT("Defeated");
	};
	Host = NewObject<UDreamSkillComponent>(Body);
	Host->RegisterComponent();
	Host->bAutoAdvance = false;
	FString Error;
	if (!Host->Equip(Set, NewObject<UDreamSkillMinimalBackend>(Host.Get()), Error)) { return false; }
	Leases = MakeShared<FDreamSkillLeaseTable>();
	if (!Host->BindRoles([Weak = Receiver](const FDreamSkillActionHandle&, const FDreamSkillRoleDeclaration& SourceRole,
		TArray<FDreamSkillRoleValue>& Out, FString&)
	{
		if (SourceRole.Source != TEXT("Target") || !Weak.IsValid()) { return false; }
		auto& Value = Out.AddDefaulted_GetRef();
		Value.Id = 2;
		Value.Object = Weak.Get();
		return true;
	}, Leases)) { return false; }

	// Hold the authoritative clock at contact or just beyond commit until real logout.
	HeldAtMs = bAfterCommit ? 801 : 450;
	return Host->Request(TEXT("Moon")).Committed() && Host->AdvanceTo(Host->Current(), HeldAtMs)
		&& Host->Snapshot().LocalMs == HeldAtMs && Hero->IsPaired() && Partner->IsPaired() && Player->IsMoveInputIgnored()
		&& Body->GetCharacterMovement()->MovementMode == MOVE_None && Target->GetCharacterMovement()->MovementMode == MOVE_None
		&& Leases->Num() == 2 && Locks == 1 && Restores == 0 && DamageEvents == int32(bAfterCommit);
}

void ADskPairWireMode::Logout(AController* Exiting)
{
	if (bArmed && Exiting == Peer.Get())
	{
		LoggedOutAt = FPlatformTime::Seconds();
		UE_LOG(LogTemp, Display, TEXT("PAIRWIRE SERVER LOGOUT timeMs=%d damage=%d"), HeldAtMs, DamageEvents);
	}
	Super::Logout(Exiting);
}

void ADskPairWireMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Deadline) { return; }
	const double Now = FPlatformTime::Seconds();
	if (Now > Deadline) { FailProbe(TEXT("timeout")); return; }
	if (!bArmed) { return; }
	if (!Host.IsValid() || !Hero.IsValid()) { FailProbe(TEXT("surviving host lost")); return; }
	if (!LoggedOutAt)
	{
		if (!Host->IsActiveSkill() || !Hero->IsPaired() || Leases->Num() != 2 || Restores != 0)
		{
			FailProbe(TEXT("premature release"));
		}
		return;
	}
	auto* Driver = GetWorld()->GetNetDriver();
	if (!Driver || !Driver->ClientConnections.IsEmpty() || (Receiver.IsValid() && Receiver->GetController())) { return; }
	// A retained pawn may only lose possession. Give the normal runtime validity check
	// one millisecond, still strictly before the next marker. Never force a stop here.
	if (!bCheckedLoss)
	{
		bCheckedLoss = true;
		if (Host->IsActiveSkill()) { Host->AdvanceTo(Host->Current(), HeldAtMs + 1); }
		return;
	}
	if (Now - LoggedOutAt < 0.25) { return; }
	auto* Survivor = Cast<ACharacter>(Hero->GetOwner());
	if (!Survivor || Host->IsActiveSkill() || Hero->IsPaired() || Leases->Num() != 0 || Locks != 1 || Restores != 1
		|| Survivor->GetCharacterMovement()->MovementMode != MOVE_Flying || DamageEvents != int32(bAfterCommit))
	{
		FailProbe(TEXT("cleanup or commit count"));
		return;
	}
	SetActorTickEnabled(false);
	UE_LOG(LogTemp, Display, TEXT("PAIRWIRE SERVER PASS afterCommit=%d peers=0 active=0 leases=0 restored=1 damage=%d pawnEnded=%d"),
		int32(bAfterCommit), DamageEvents, int32(!Receiver.IsValid()));
	FPlatformMisc::RequestExit(false);
}
