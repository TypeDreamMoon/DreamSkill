// Copyright DreamMoon. All Rights Reserved.

#include "DskTravelMode.h"

#include "DreamSkillComponent.h"
#include "DreamSkillResources.h"
#include "DreamSkillScheduler.h"
#include "DskHostTests.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "UObject/Package.h"

namespace UE::DreamSkill::Tests::Travel
{
	static const TCHAR* Map(int32 Leg)
	{
		return Leg % 2 ? TEXT("/Engine/Maps/Templates/Template_Default") : TEXT("/Engine/Maps/Entry");
	}

	// A dedicated process with one game instance. Only weak references may cross the map boundary.
	struct FProgress
	{
		TWeakObjectPtr<UGameInstance> Instance;
		TWeakObjectPtr<UWorld> OldWorld;
		TWeakObjectPtr<UDreamSkillComponent> OldHost;
		TWeakObjectPtr<UDskAsyncTestBackend> OldBackend;
		TWeakObjectPtr<UDreamSkillScheduler> OldClock;
		TWeakObjectPtr<UDreamSkillResources> OldCache;
		FDreamSkillActionHandle OldAction;
		FGuid OldLease;
		int32 Requested = 0, Leg = 0, Active = 0, Pending = 0, Reclaimed = 0;
		double Deadline = 0.;
		bool bFinished = false;
	};
	static FProgress Progress;

	static void Fail(const FString& Why)
	{
		if (Progress.bFinished) { return; }
		Progress.bFinished = true;
		UE_LOG(LogTemp, Error, TEXT("DSKTRAVEL FAIL leg=%d/%d reason=%s"), Progress.Leg, Progress.Requested, *Why);
		FPlatformMisc::RequestExitWithStatus(false, 1);
	}

	static bool Watchdog(float)
	{
		if (Progress.bFinished || IsEngineExitRequested()) { return false; }
		if (FPlatformTime::Seconds() > Progress.Deadline)
		{
			Fail(TEXT("Next world did not enter the expected probe mode or the scheduler did not advance."));
			return false;
		}
		return true;
	}
}

ADskTravelMode::ADskTravelMode(const FObjectInitializer& Initializer) : Super(Initializer)
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
}

void ADskTravelMode::FailProbe(FString Why)
{
	bReady = false;
	SetActorTickEnabled(false);
	UE::DreamSkill::Tests::Travel::Fail(Why);
}

void ADskTravelMode::BeginPlay()
{
	Super::BeginPlay();
	using namespace UE::DreamSkill::Tests::Travel;
	FString Count;
	if (GIsEditor || IsRunningCommandlet() || !IsRunningGame() || GetNetMode() != NM_Standalone ||
		!FParse::Param(FCommandLine::Get(), TEXT("game")) ||
		!FParse::Value(FCommandLine::Get(), TEXT("DreamSkillTravel="), Count) || Progress.bFinished) { return; }
	int32 Requested = 0;
	if (Count.Len() > 3 || !Count.IsNumeric() || !LexTryParseString(Requested, *Count) ||
		Requested < 2 || Requested > 128 || Requested % 2)
	{
		FailProbe(TEXT("Use an even DreamSkillTravel leg count in [2, 128]."));
		return;
	}
	const auto* World = GetWorld();
	if (!World->GetGameInstance() || World->GetOutermost()->GetName() != Map(Progress.Leg))
	{
		FailProbe(TEXT("Unexpected map or game instance."));
		return;
	}
	Progress.Deadline = FPlatformTime::Seconds() + 90.;
	if (!Progress.Requested)
	{
		Progress.Instance = World->GetGameInstance();
		Progress.Requested = Requested;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Watchdog), 1.f);
	}
	else if (Progress.Instance.Get() != World->GetGameInstance() || Progress.Requested != Requested ||
		Progress.Leg != Progress.Active + Progress.Pending || !Progress.Leg)
	{
		FailProbe(TEXT("Unexpected session or missing departure."));
		return;
	}
	if (Progress.Leg) { GEngine->ForceGarbageCollection(true); }
	bPending = (Progress.Leg % 2) != 0;
	bReady = true;
	SetActorTickEnabled(true);
	UE_LOG(LogTemp, Display, TEXT("DSKTRAVEL begin leg=%d map=%s"), Progress.Leg, Map(Progress.Leg));
}

bool ADskTravelMode::EquipProbe()
{
	using namespace UE::DreamSkill::Tests::Travel;
	UWorld* Game = GetWorld();
	auto* Cache = Game->GetSubsystem<UDreamSkillResources>();
	auto* Clock = Game->GetSubsystem<UDreamSkillScheduler>();
	if (!Cache || !Clock || Cache->Stats().Leases || Clock->NumScheduled() ||
		(Progress.Leg && Cache->Release(Progress.OldLease))) { return false; }

	Host = NewObject<UDreamSkillComponent>(this);
	Host->RegisterComponent();
	Host->TimeoutMs = 120000;
	Backend = NewObject<UDskAsyncTestBackend>(Host);
	Backend->bPending = bPending;
	auto* Set = NewObject<UDreamSkillSet>();
	Set->SetId = TEXT("TravelTest");
	Set->Backend = Backend->Kind();
	auto* Skill = NewObject<UDreamSkillAsset>(Set);
	Set->Skills.Add(TEXT("Blade"), Skill);
	Skill->Definition.SkillId = TEXT("Jab");
	Skill->Definition.Entry = TEXT("Thrust");
	Skill->Definition.Ability = TEXT("AsyncAbility");
	auto& Action = Skill->Definition.Actions.AddDefaulted_GetRef();
	Action.Id = Skill->Definition.Entry;
	Action.DurationMs = 120000;
	auto& Binding = Set->RoleDeclarations.Add(TEXT("Partner"));
	Binding.Name = Binding.Source = TEXT("Partner");
	Binding.Access = EDreamSkillRoleAccess::Write;
	Binding.bExplicit = true;
	auto* Partner = Game->SpawnActor<AActor>();
	if (!Partner) { return false; }
	Table = MakeShared<FDreamSkillLeaseTable>();
	FString Error;
	if (!Host->Equip(Set, Backend, Error) || !Host->BindRoles([Target = TWeakObjectPtr<AActor>(Partner)](
		const FDreamSkillActionHandle&, const FDreamSkillRoleDeclaration&, TArray<FDreamSkillRoleValue>& Values, FString&)
	{
		if (!Target.IsValid()) { return false; }
		auto& Value = Values.AddDefaulted_GetRef();
		Value.Id = 1;
		Value.Object = Target.Get();
		return true;
	}, Table)) { return false; }

	AssetLease = Cache->Acquire(FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube")));
	VisitsAtStart = Clock->NumVisits();
	const auto Expected = bPending ? EDreamSkillResult::Pending : EDreamSkillResult::CommittedRunning;
	return AssetLease.IsValid() && Cache->Stats().Leases == 1 && Host->Request(TEXT("Blade")).Result == Expected &&
		Table->Num() == 1 && Clock->NumScheduled() == 1 && (!Progress.Leg || !Host->Stop(Progress.OldAction));
}

bool ADskTravelMode::ReleaseProbe()
{
	const auto Last = Backend->Last;
	auto* Cache = GetWorld()->GetSubsystem<UDreamSkillResources>();
	auto* Clock = GetWorld()->GetSubsystem<UDreamSkillScheduler>();
	if (!Cache || !Clock || !Cache->Release(AssetLease)) { return false; }
	Cache->Trim();
	const auto Stats = Cache->Stats();
	return !Stats.Leases && !Stats.Loading && !Stats.Queued && !Stats.Entries && !Stats.PinnedBytes &&
		!Clock->NumScheduled() && !Host->HasPending() && !Host->IsActiveSkill() && !Table->Num() &&
		!Backend->bEquipped && Backend->Live.IsEmpty() &&
		(bPending ? Backend->Aborts.Contains(Last.RequestId) : Backend->Stops.Contains(Last.Handle));
}

void ADskTravelMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	using namespace UE::DreamSkill::Tests::Travel;
	if (!bReady || bLeaving || Progress.bFinished) { return; }
	if (!Host)
	{
		if (Progress.Leg)
		{
			// Wait for the next engine collection, not only pending-kill flags.
			if (Progress.OldWorld.IsValid(true, true) || Progress.OldHost.IsValid(true, true) ||
				Progress.OldBackend.IsValid(true, true) || Progress.OldCache.IsValid(true, true) ||
				Progress.OldClock.IsValid(true, true)) { return; }
			Progress.Reclaimed += 5;
		}
		if (!EquipProbe()) { FailProbe(TEXT("Unable to acquire a fresh standalone cast, role, resource or scheduler slot.")); }
		return;
	}
	auto* World = GetWorld();
	auto* Clock = World->GetSubsystem<UDreamSkillScheduler>();
	if (!Clock) { FailProbe(TEXT("Missing world scheduler.")); return; }
	if (Clock->NumVisits() <= VisitsAtStart || (!bPending && Host->IsActiveSkill() && Host->Snapshot().LocalMs == 0)) { return; }
	if (Table->Num() != 1 || Host->HasPending() != bPending || Host->IsActiveSkill() == bPending ||
		(!bPending && (!Backend->IsLive(Host->Current()) || Host->Snapshot().LocalMs <= 0)))
	{
		FailProbe(TEXT("The probe lost ownership before departure."));
		return;
	}
	if (Progress.Leg == Progress.Requested)
	{
		Host->Unequip();
		if (!ReleaseProbe() || Progress.Active * 2 != Progress.Requested || Progress.Pending != Progress.Active ||
			Progress.Reclaimed != 5 * Progress.Requested)
		{
			FailProbe(TEXT("Unbalanced final ledger."));
			return;
		}
		Progress.bFinished = true;
		bReady = false;
		SetActorTickEnabled(false);
		UE_LOG(LogTemp, Display, TEXT("DSKTRAVEL PASS legs=%d worlds=%d active=%d pending=%d reclaimed=%d final=clean"),
			Progress.Leg, Progress.Leg + 1, Progress.Active, Progress.Pending, Progress.Reclaimed);
		FPlatformMisc::RequestExitWithStatus(false, 0);
		return;
	}
	if (!FPackageName::DoesPackageExist(Map(Progress.Leg + 1))) { FailProbe(TEXT("Next engine map unavailable.")); return; }
	bLeaving = true;
	Progress.OldWorld = World;
	Progress.OldHost = Host;
	Progress.OldBackend = Backend;
	Progress.OldCache = World->GetSubsystem<UDreamSkillResources>();
	Progress.OldClock = Clock;
	Progress.OldAction = Backend->Last.Handle;
	Progress.OldLease = AssetLease;
	UGameplayStatics::OpenLevel(this, FName(Map(Progress.Leg + 1)), true, TEXT("game=/Script/DreamSkillTests.DskTravelMode"));
}

void ADskTravelMode::EndPlay(const EEndPlayReason::Type Reason)
{
	// The active skill component belongs to this mode. Use its ordinary EndPlay
	// teardown rather than cancelling or unequipping it before OpenLevel.
	Super::EndPlay(Reason);
	using namespace UE::DreamSkill::Tests::Travel;
	if (!bReady || Progress.bFinished) { return; }
	bReady = false;
	if (!bLeaving || Reason != EEndPlayReason::LevelTransition || !ReleaseProbe())
	{
		FailProbe(TEXT("Unbalanced or unexpected map departure."));
		return;
	}
	if (bPending) { ++Progress.Pending; }
	else { ++Progress.Active; }
	UE_LOG(LogTemp, Display, TEXT("DSKTRAVEL end leg=%d pending=%d handles=0 roles=0 assets=0 scheduled=0"),
		Progress.Leg, int32(bPending));
	++Progress.Leg;
}
