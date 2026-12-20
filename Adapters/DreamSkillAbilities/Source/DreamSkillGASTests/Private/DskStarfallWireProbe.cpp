// Copyright DreamMoon. All Rights Reserved.

#include "DskStarfallWireProbe.h"
#include "DskStarfallWireRender.h"
#include "DskStarfallTests.h"
#include "DskHostTests.h"
#include "DreamSkillComponent.h"
#include "DreamSkillPresentationComponent.h"
#include "DreamSkillSpacePlayer.h"
#include "Components/SceneComponent.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace UE::DreamSkill::Tests::StarfallWire
{
	// The server sends only authorized sample times. Skipping never sends an RPC back.
	static constexpr int32 Frames[] = { 100, 350, 1200, 2600, 2750, 2775, 2800, 3400, 3600 };

	static bool Rendered()
	{
		return FParse::Param(FCommandLine::Get(), TEXT("DreamSkillStarfallWireRendered"));
	}

	static bool Enabled()
	{
		const TCHAR* Args = FCommandLine::Get();
		FString Address;
		return !GIsEditor && !IsRunningCommandlet() && FParse::Param(Args, TEXT("DreamSkillStarfallWire"))
			&& FParse::Value(Args, TEXT("MULTIHOME="), Address) && Address == TEXT("127.0.0.1");
	}

	static bool Loopback(UNetConnection* Connection)
	{
		return Connection && Connection->LowLevelGetRemoteAddress(false) == TEXT("127.0.0.1");
	}
}

bool ADskStarfallWireController::IsWireClient() const
{
	using namespace UE::DreamSkill::Tests::StarfallWire;
	auto* Driver = GetWorld()->GetNetDriver();
	return Enabled() && IsRunningGame() && GetNetMode() == NM_Client && IsLocalPlayerController()
		&& Driver && Loopback(Driver->ServerConnection.Get());
}

void ADskStarfallWireController::FailProbe(const TCHAR* Reason)
{
	UE_LOG(LogTemp, Error, TEXT("STARWIRE FAIL client skip=%d next=%d cause=%s detail=%s"),
		int32(bSkip), Next, Reason, Show ? *Show->LastError() : TEXT(""));
	FPlatformMisc::RequestExitWithStatus(false, 1);
}

bool ADskStarfallWireController::PrepareObserver(const FString& Fingerprint, FString& Error)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
	using namespace UE::DreamSkill::Tests::StarfallWire;
	bSkip = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillStarfallSkip"));
	Publication = UE::DreamSkill::Tests::Starfall::LoadWireSet(Error);
	auto* Set = Publication.Get();
	if (!Set || !Set->FindSkill(TEXT("Ultimate")) || Set->Fingerprint != Fingerprint)
	{
		if (Error.IsEmpty()) { Error = TEXT("source fingerprint mismatch"); }
		return false;
	}

	// No combat, ASC, predicted input or client request. Only bind the approved presentation.
	auto* Avatar = GetWorld()->SpawnActor<AActor>();
	if (!Avatar) { Error = TEXT("local actor"); return false; }
	if (!Rendered())
	{
		auto* Origin = NewObject<USceneComponent>(Avatar);
		Avatar->SetRootComponent(Origin);
		Origin->RegisterComponent();
	}
	bAutoManageActiveCameraTarget = false;
	if (!GetHUD()) { SpawnDefaultHUD(); }
	if (!GetViewTarget() || !GetHUD()) { Error = TEXT("controller view or HUD unavailable"); return false; }
	GetHUD()->bShowHUD = true;
	LocalHost = NewObject<UDreamSkillComponent>(Avatar);
	LocalHost->RegisterComponent();
	auto* Inert = NewObject<UDskAsyncTestBackend>(LocalHost.Get());
	Inert->Denial = TEXT("ObserverOnly");
	auto* ViewSet = DuplicateObject<UDreamSkillSet>(Set, Avatar);
	ViewSet->Backend = Inert->Kind();
	Show = NewObject<UDreamSkillPresentationComponent>(Avatar);
	Show->RegisterComponent();
	if (!LocalHost->Equip(ViewSet, Inert, Error) || !Show->Bind(LocalHost.Get(), Set) ||
		!Show->SetViewer(this, EDreamSkillViewPolicy::Full))
	{
		if (Error.IsEmpty()) { Error = TEXT("viewer bind"); }
		return false;
	}
	if (Rendered())
	{
#if DSK_WITH_REALM
		Render = MakeShared<FDskStarfallWireRender>();
		if (!Render->Warm(*this, *Show.Get(), Error)) { return false; }
#else
		Error = TEXT("DreamRealm is required for rendered wire mode");
		return false;
#endif
	}
	Original = GetViewTarget();
	return Original.IsValid();
#else
	Error = TEXT("Requires the editor build with DreamStage");
	return false;
#endif
}

void ADskStarfallWireController::ClientWarmStarfall_Implementation(const FString& Fingerprint)
{
	if (!IsWireClient()) { return; }
	FString Error;
	if (!UE::DreamSkill::Tests::StarfallWire::Rendered() || LocalHost || !PrepareObserver(Fingerprint, Error))
	{
		FailProbe(Error.IsEmpty() ? TEXT("render mode disagreement or duplicate prewarm") : *Error);
	}
}

void ADskStarfallWireController::ClientStartStarfall_Implementation(FGuid OwnerId, FGuid Execution, int32 Version, const FString& Fingerprint)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
	if (!IsWireClient()) { return; }
	if (Handle.ExecutionId.IsValid() || !OwnerId.IsValid() || !Execution.IsValid()) { FailProbe(TEXT("unexpected start")); return; }
	FString Error;
	if (UE::DreamSkill::Tests::StarfallWire::Rendered())
	{
#if DSK_WITH_REALM
		if (!Render || !Render->Ready(Error)) { FailProbe(Error.IsEmpty() ? TEXT("no prewarm") : *Error); return; }
#else
		FailProbe(TEXT("missing DreamRealm"));
		return;
#endif
	}
	else if (LocalHost || !PrepareObserver(Fingerprint, Error)) { FailProbe(*Error); return; }
	const auto* Set = Publication.Get();
	const auto* Skill = Set ? Set->FindSkill(TEXT("Ultimate")) : nullptr;
	if (!Skill || Set->Fingerprint != Fingerprint || Skill->Version != Version) { FailProbe(TEXT("source identity")); return; }
	Handle = {OwnerId, Execution, Skill->Entry, 1, Version};
	FDreamSkillRequest Request;
	Request.Handle = Handle;
	Request.RequestId = Execution;
	Request.Slot = TEXT("Ultimate");
	Request.Definition = MakeShared<FDreamSkillDefinition>(*Skill);
	Request.FrameRate = Set->FrameRate;
	Show->BeginAction(Request);
	if (!Show->IsViewing(this) || GetViewTarget() == Original.Get() || GetHUD()->bShowHUD)
	{
		FailProbe(TEXT("local camera did not take over"));
		return;
	}
	UE_LOG(LogTemp, Display, TEXT("STARWIRE CLIENT START cast=%s skip=%d loopback=1 localCamera=1"),
		*Execution.ToString(), int32(bSkip));
#endif
}

void ADskStarfallWireController::ClientSampleStarfall_Implementation(FGuid Execution, int32 AtMs)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
	using namespace UE::DreamSkill::Tests::StarfallWire;
	if (!IsWireClient()) { return; }
	if (!Show || !LocalHost || Handle.ExecutionId != Execution || Next >= UE_ARRAY_COUNT(Frames) || AtMs != Frames[Next++])
	{
		FailProbe(TEXT("unexpected generation or sample order"));
		return;
	}
	if (Render) { PendingSamples.Add(AtMs); }
	else { ApplySample(AtMs); }
#endif
}

void ADskStarfallWireController::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
#if DSK_WITH_REALM && DSK_WITH_STAGE
	if (!Render || !IsWireClient()) { return; }
	FString Error;
	// Keep reliable arrival order; a slow GPU may delay only this viewer, never the server clock.
	if (!Render->CanAdvance(Error))
	{
		if (!Error.IsEmpty()) { FailProbe(*Error); }
		return;
	}
	if (!PendingSamples.IsEmpty())
	{
		const int32 At = PendingSamples[0];
		PendingSamples.RemoveAt(0);
		ApplySample(At);
	}
#endif
}

void ADskStarfallWireController::ApplySample(int32 AtMs)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
#if DSK_WITH_REALM
	if (Render) { Render->Scenery.Pose(AtMs); }
#endif
	Show->Sample(Handle, AtMs);
	if (AtMs == 1200)
	{
		const auto Status = Show->SpaceStatus(this);
		if (!Show->IsViewing(this) || (Render ? !Status.bShown || Status.bFallback : !Status.bFallback || Status.bShown))
		{
			FailProbe(TEXT("unexpected local space before skip"));
			return;
		}
		if (bSkip)
		{
			bSkipped = Show->Skip(Handle);
			if (!bSkipped || Show->Skip(Handle)) { FailProbe(TEXT("skip was not one-shot")); return; }
		}
	}
#if DSK_WITH_REALM
	if (Render)
	{
		FString Error;
		if (!Render->Inspect(Handle, AtMs, bSkipped, Error)) { FailProbe(*Error); return; }
	}
#endif
	const bool bExpected = !bSkipped && AtMs < 3400;
	if (!GetHUD() || Show->IsViewing(this) != bExpected || Show->IsPlaying() != bExpected ||
		GetHUD()->bShowHUD == bExpected || IsMoveInputIgnored() != bExpected || IsLookInputIgnored() != bExpected ||
		!Original.IsValid() || (GetViewTarget() == Original.Get()) == bExpected || LocalHost->IsActiveSkill() || LocalHost->Combat())
	{
		FailProbe(TEXT("unexpected camera, HUD, control or gameplay state"));
		return;
	}
	if (AtMs == 2600) { bContinued = Show->IsViewing(this); }
	if (AtMs == 1200 || AtMs == 2600 || AtMs == 2800 || AtMs == 3400)
	{
		UE_LOG(LogTemp, Display, TEXT("STARWIRE CLIENT SAMPLE cast=%s at=%d skip=%d active=%d hud=%d"),
			*Handle.ExecutionId.ToString(), AtMs, int32(bSkipped), int32(Show->IsViewing(this)), int32(GetHUD()->bShowHUD));
	}
	if (AtMs != 3600) { return; }
	const FGuid Execution = Handle.ExecutionId;
	Show->EndAction(Handle, true);
	LocalHost->Unequip();
	if (bSkipped != bSkip || bContinued == bSkip || Show->IsPlaying() || GetViewTarget() != Original.Get())
	{
		FailProbe(TEXT("exit state"));
		return;
	}
	UE_LOG(LogTemp, Display, TEXT("STARWIRE CLIENT PASS skip=%d cast=%s continued2600=%d restored=1 path=%s independentOutput=%d"),
		int32(bSkipped), *Execution.ToString(), int32(bContinued), Render ? TEXT("Hybrid") : TEXT("WorldFallback"), int32(Render.IsValid()));
#if DSK_WITH_REALM
	if (Render) { Render->Close(); Render.Reset(); }
#endif
	GetWorld()->GetNetDriver()->ServerConnection->Close();
	FPlatformMisc::RequestExit(false);
#endif
}

void ADskStarfallWireController::EndPlay(const EEndPlayReason::Type Reason)
{
	if (IsValid(LocalHost.Get())) { LocalHost->Unequip(); }
#if DSK_WITH_REALM && DSK_WITH_STAGE
	if (Render) { Render->Close(); Render.Reset(); }
#endif
	Super::EndPlay(Reason);
}

ADskStarfallWireMode::ADskStarfallWireMode(const FObjectInitializer& Init) : Super(Init)
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	PlayerControllerClass = ADskStarfallWireController::StaticClass();
	bStartPlayersAsSpectators = true;
}

void ADskStarfallWireMode::BeginPlay()
{
	Super::BeginPlay();
	if (!UE::DreamSkill::Tests::StarfallWire::Enabled() || GetNetMode() != NM_DedicatedServer) { return; }
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
	const bool bRendered = UE::DreamSkill::Tests::StarfallWire::Rendered();
#if !DSK_WITH_REALM
	if (bRendered) { FailProbe(TEXT("rendered mode requires DreamRealm")); return; }
#endif
	Deadline = FPlatformTime::Seconds() + (bRendered ? 150. : 90.);
	SetActorTickEnabled(true);
	UE_LOG(LogTemp, Display, TEXT("STARWIRE SERVER READY peers=2 loopback=1"));
#else
	FailProbe(TEXT("Requires editor development build with DreamStage"));
#endif
}

void ADskStarfallWireMode::FailProbe(const FString& Reason)
{
	SetActorTickEnabled(false);
	Deadline = 0.;
	UE_LOG(LogTemp, Error, TEXT("STARWIRE FAIL server cause=%s peers=%d disconnected=%d next=%d"),
		*Reason, Peers.Num(), Disconnected, Next);
	FPlatformMisc::RequestExitWithStatus(false, 1);
}

void ADskStarfallWireMode::PostLogin(APlayerController* NewPlayer)
{
	Super::PostLogin(NewPlayer);
	if (!Deadline) { return; }
	auto* Peer = Cast<ADskStarfallWireController>(NewPlayer);
	if (!Peer || Peer->IsLocalPlayerController() || Peers.Num() >= 2 ||
		!UE::DreamSkill::Tests::StarfallWire::Loopback(Peer->GetNetConnection()))
	{
		FailProbe(TEXT("expected two remote loopback players"));
		return;
	}
	Peers.Add(Peer);
	UE_LOG(LogTemp, Display, TEXT("STARWIRE SERVER JOIN count=%d"), Peers.Num());
	if (Peers.Num() == 2) { ReadyAt = FPlatformTime::Seconds() + 1.; }
}

void ADskStarfallWireMode::Logout(AController* Exiting)
{
	if (Deadline && Peers.ContainsByPredicate([Exiting](const auto& Peer) { return Peer.Get() == Exiting; }))
	{
		if (!bSettled) { FailProbe(TEXT("premature disconnect")); }
		else { ++Disconnected; }
	}
	Super::Logout(Exiting);
}

void ADskStarfallWireMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
	using namespace UE::DreamSkill::Tests;
	using namespace StarfallWire;
	if (!Deadline) { return; }
	const double Now = FPlatformTime::Seconds();
	if (Now > Deadline) { FailProbe(TEXT("timeout")); return; }
	auto* Driver = GetWorld()->GetNetDriver();
	if (bSettled)
	{
		if (Disconnected == 2 && Driver && Driver->ClientConnections.IsEmpty())
		{
			Deadline = 0.;
			SetActorTickEnabled(false);
			UE_LOG(LogTemp, Display, TEXT("STARWIRE SERVER PASS cast=%s peers=0 disconnected=2 %s"), *Handle.ExecutionId.ToString(), *Evidence);
			FPlatformMisc::RequestExit(false);
		}
		return;
	}
	if (Peers.Num() != 2 || Now < ReadyAt) { return; }
	for (const auto& Peer : Peers)
	{
		auto* Connection = Peer.IsValid() ? Peer->GetNetConnection() : nullptr;
		if (!Loopback(Connection)) { FailProbe(TEXT("connection lost")); return; }
		if (Connection->GetClientWorldPackageName().IsNone()) { return; }
	}
	if (!Prepared && Rendered())
	{
		FString Error;
		Prepared = Starfall::LoadWireSet(Error);
		if (!Prepared) { FailProbe(Error); return; }
		for (const auto& Peer : Peers) { Peer->ClientWarmStarfall(Prepared->Fingerprint); }
		ReadyAt = FPlatformTime::Seconds() + 20.;
		UE_LOG(LogTemp, Display, TEXT("STARWIRE SERVER PREWARM peers=2 graceSeconds=20"));
		return;
	}
	if (!Battle)
	{
		FString Error;
		auto* Set = Prepared ? Prepared.Get() : Starfall::LoadWireSet(Error);
		if (Set) { Battle = Starfall::BeginWireBattle(*GetWorld(), *Set, Handle, Error); }
		if (!Battle) { FailProbe(TEXT("start failed ") + Error); return; }
		StartedAt = GetWorld()->GetTimeSeconds();
		for (const auto& Peer : Peers) { Peer->ClientStartStarfall(Handle.Owner, Handle.ExecutionId, Handle.Version, Set->Fingerprint); }
		UE_LOG(LogTemp, Display, TEXT("STARWIRE SERVER START cast=%s peers=2 payment=100 cooldown=18"), *Handle.ExecutionId.ToString());
	}
	const double TimeMs = (GetWorld()->GetTimeSeconds() - StartedAt) * 1000.;
	while (Next < UE_ARRAY_COUNT(Frames) && Frames[Next] <= TimeMs)
	{
		const int32 At = Frames[Next++];
		if (!Starfall::AdvanceWireBattle(*Battle, At, Evidence)) { FailProbe(Evidence); return; }
		for (const auto& Peer : Peers) { Peer->ClientSampleStarfall(Handle.ExecutionId, At); }
		UE_LOG(LogTemp, Display, TEXT("STARWIRE SERVER SAMPLE cast=%s at=%d worldMs=%.2f"), *Handle.ExecutionId.ToString(), At, TimeMs);
		if (At == 3600) { bSettled = true; }
	}
#endif
}

void ADskStarfallWireMode::EndPlay(const EEndPlayReason::Type Reason)
{
	Deadline = 0.;
	Battle.Reset();
	Super::EndPlay(Reason);
}
