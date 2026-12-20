// Copyright DreamMoon. All Rights Reserved.

#include "DskSandboxWireProbe.h"
#include "DreamSkillSandbox.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"

namespace UE::DreamSkill::Tests::SandboxWire
{
	static constexpr int32 JoinMs = 640, EndMs = 4160;

	static bool Enabled()
	{
		const TCHAR* Args = FCommandLine::Get();
		FString Address;
		return !GIsEditor && !IsRunningCommandlet() && FParse::Param(Args, TEXT("DreamSkillSandboxWire"))
			&& FParse::Value(Args, TEXT("MULTIHOME="), Address) && Address == TEXT("127.0.0.1");
	}

	static bool Loopback(UNetConnection* Connection)
	{
		return Connection && Connection->LowLevelGetRemoteAddress(false) == TEXT("127.0.0.1");
	}

	// Two non-overlapping segments. The late player reconstructs the first from zero in its own
	// sandbox. Neither the authority nor player one rewinds or re-applies that segment.
	static TArray<FDskSandboxWireInput> Script(int32 ThroughMs)
	{
		using Sandbox::ECommand;
		if (ThroughMs == JoinMs) { return { {0, uint8(ECommand::Strike)} }; }
		return { {640, uint8(ECommand::Bolt)}, {1440, uint8(ECommand::Strike)},
			{1504, uint8(ECommand::Cancel)}, {2080, uint8(ECommand::Execute)} };
	}

	struct FPlayback
	{
		FGuid Run;
		int32 Peer = 0, ThroughMs = 0, FirstEvent = 0, NextInput = 0;
		TArray<FDskSandboxWireInput> Inputs;
		TArray<FString> Rows;
		FString Snapshot;
		TUniquePtr<Sandbox::FSession> Session;

		void Arm(int32 Through, const TArray<FDskSandboxWireInput>& Commands)
		{
			ThroughMs = Through;
			FirstEvent += Rows.Num();
			Rows.Reset();
			Snapshot.Reset();
			Inputs = Commands;
			NextInput = 0;
		}

		// A nonempty Snapshot denotes a checked, paused checkpoint.
		bool Advance(UWorld& Host, FString& Error)
		{
			if (!Session)
			{
				if (!Host.GetGameInstance()) { Error = TEXT("missing game instance"); return false; }
				Session = MakeUnique<Sandbox::FSession>(Host.GetGameInstance());
				if (!Session->Start(Sandbox::FConfig{}))
				{
					Error = TEXT("start ") + Session->State().Error;
					return false;
				}
			}
			Session->Tick(0.);
			const auto& State = Session->State();
			if (!State.Error.IsEmpty()) { Error = State.Error; return false; }
			if (!State.bReady) { return true; }
			auto* World = Session->World();
			if (!State.bPaused || !World || World == &Host || World->GetNetDriver())
			{
				Error = TEXT("expected a paused independent world without a network driver");
				return false;
			}
			if (!Snapshot.IsEmpty()) { return true; }
			const int32 Now = State.Frame.Ms;
			while (Inputs.IsValidIndex(NextInput) && Inputs[NextInput].AtMs == Now)
			{
				Sandbox::FInput Input;
				Input.Command = Sandbox::ECommand(Inputs[NextInput++].Command);
				Session->Input(Input);
			}
			Session->SingleStep();
			if (State.Frame.Ms != Now + 16 || State.Frame.Ms > ThroughMs)
			{
				Error = FString::Printf(TEXT("step from=%d to=%d %s"), Now, State.Frame.Ms, *State.Error);
				return false;
			}
			return State.Frame.Ms != ThroughMs || Inspect(Error);
		}

		bool Inspect(FString& Error)
		{
			const auto& Frame = Session->State().Frame;
			const auto& Events = Session->Events();
			const bool bFinal = ThroughMs == EndMs;
			int32 Hits = 0, Launches = 0, Interrupts = 0, Deaths = 0, Starts = 0, Finishes = 0;
			TSet<FString> Unique;
			constexpr int32 Damage[] = { 20, 15, 65 };
			for (int32 Index = 0; Index < Events.Num(); ++Index)
			{
				const auto& E = Events[Index];
				const FString Row = FString::Printf(TEXT("ms=%d kind=%s source=%d target=%d value=%d detail=%s"),
					E.Ms, *E.Kind.ToString(), E.Source, E.Target, E.Value, *E.Detail);
				if (Index >= FirstEvent)
				{
					Rows.Add(Row);
					UE_LOG(LogTemp, Display, TEXT("SBOXWIRE EVENT run=%s peer=%d seq=%d %s"), *Run.ToString(), Peer, Index, *Row);
				}
				bool bDuplicate = false;
				Unique.Add(Row, &bDuplicate);
				if (bDuplicate || E.Kind == TEXT("Reject") || E.Kind == TEXT("Blocked") || E.Kind == TEXT("Fault") ||
					E.Ms > ThroughMs || E.Ms < 0 ||
					(Index > 0 && E.Ms < Events[Index - 1].Ms))
				{
					Error = Row;
					return false;
				}
				if (E.Kind == TEXT("Hit"))
				{
					if (Hits >= UE_ARRAY_COUNT(Damage) || E.Value != Damage[Hits] || E.Source != 0 || E.Target != 1)
					{
						Error = TEXT("unexpected hit ") + Row;
						return false;
					}
					++Hits;
				}
				Launches += E.Kind == TEXT("Launch");
				Interrupts += E.Kind == TEXT("Interrupt");
				Deaths += E.Kind == TEXT("Death");
				Starts += E.Kind == TEXT("Start");
				Finishes += E.Kind == TEXT("Finish");
			}
			Snapshot = FString::Printf(TEXT("ms=%d events=%d hits=%d launches=%d interrupts=%d deaths=%d target=%d projectiles=%d slot=%s ai=%d skip=%d"),
				Frame.Ms, Events.Num(), Hits, Launches, Interrupts, Deaths, Frame.Target, Frame.Projectiles,
				*Frame.Slot.ToString(), int32(Frame.bAI), int32(Frame.bSkipped));
			for (const auto& Unit : Frame.Units)
			{
				Snapshot += FString::Printf(TEXT(" unit=%d team=%d hp=%d/%d pos=(%.4f,%.4f,%.4f) action=%s@%d"),
					Unit.Id, Unit.Team, Unit.HP, Unit.MaxHP, Unit.Position.X, Unit.Position.Y, Unit.Position.Z,
					*Unit.Action.ToString(), Unit.ActionMs);
			}
			if (NextInput != Inputs.Num() || Starts != (bFinal ? 4 : 1) || Finishes != (bFinal ? 3 : 1) ||
				Hits != (bFinal ? 3 : 1) || Launches != int32(bFinal) ||
				Interrupts != int32(bFinal) || Deaths != int32(bFinal) || Frame.Projectiles || Frame.Units.Num() != 2 ||
				Frame.Units[0].HP != 100 || Frame.Units[1].HP != (bFinal ? 0 : 80) ||
				!Frame.Units[0].Action.IsNone() || !Frame.Units[1].Action.IsNone())
			{
				Error = TEXT("unexpected checkpoint ") + Snapshot;
				return false;
			}
			UE_LOG(LogTemp, Display, TEXT("SBOXWIRE CHECK run=%s peer=%d %s"), *Run.ToString(), Peer, *Snapshot);
			return true;
		}
	};

	static void ClientFailure(const FString& Reason)
	{
		UE_LOG(LogTemp, Error, TEXT("SBOXWIRE FAIL client cause=%s"), *Reason);
		FPlatformMisc::RequestExitWithStatus(false, 1);
	}
}

bool ADskSandboxWireController::IsWireClient() const
{
	using namespace UE::DreamSkill::Tests::SandboxWire;
	auto* Driver = GetWorld()->GetNetDriver();
	return Enabled() && IsRunningGame() && GetNetMode() == NM_Client && IsLocalPlayerController() &&
		Driver && Loopback(Driver->ServerConnection.Get());
}

void ADskSandboxWireController::ClientCompareSandbox_Implementation(FGuid RunId, int32 Peer, int32 ThroughMs,
	const TArray<FDskSandboxWireInput>& Inputs, int32 FirstEvent, const TArray<FString>& Events, const FString& Snapshot)
{
	using namespace UE::DreamSkill::Tests::SandboxWire;
	if (!IsWireClient()) { return; }
	const bool bFirst = !Playback;
	if (!RunId.IsValid() || Peer < 1 || Peer > 2 || Events.IsEmpty() || Snapshot.IsEmpty() ||
		(bFirst ? ThroughMs != JoinMs || FirstEvent != 0 :
			Playback->Run != RunId || Playback->Peer != Peer || VerifiedMs != JoinMs || ThroughMs != EndMs ||
			Playback->ThroughMs != VerifiedMs || FirstEvent != Playback->Session->Events().Num()))
	{
		ClientFailure(TEXT("unexpected run, segment or event sequence"));
		return;
	}
	const auto Expected = Script(ThroughMs);
	if (Inputs.Num() != Expected.Num()) { ClientFailure(TEXT("input count")); return; }
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		if (Inputs[Index].AtMs != Expected[Index].AtMs || Inputs[Index].Command != Expected[Index].Command)
		{
			ClientFailure(TEXT("input sequence"));
			return;
		}
	}
	if (bFirst)
	{
		Playback = MakeShared<FPlayback>();
		Playback->Peer = Peer;
		Playback->Run = RunId;
		FrameHandle = FCoreDelegates::OnEndFrame.AddUObject(this, &ADskSandboxWireController::Pump);
	}
	Playback->Arm(ThroughMs, Inputs);
	ExpectedEvents = Events;
	ExpectedSnapshot = Snapshot;
}

void ADskSandboxWireController::Pump()
{
	using namespace UE::DreamSkill::Tests::SandboxWire;
	if (!Playback || !IsWireClient()) { return; }
	FString Error;
	if (!Playback->Advance(*GetWorld(), Error)) { ClientFailure(Error); return; }
	if (VerifiedMs == Playback->ThroughMs || Playback->Snapshot.IsEmpty()) { return; }
	if (ExpectedEvents.Num() != Playback->Rows.Num()) { ClientFailure(TEXT("event count")); return; }
	for (int32 Index = 0; Index < ExpectedEvents.Num(); ++Index)
	{
		if (!ExpectedEvents[Index].Equals(Playback->Rows[Index], ESearchCase::CaseSensitive))
		{
			ClientFailure(FString::Printf(TEXT("seq=%d expected=[%s] local=[%s]"),
				Playback->FirstEvent + Index, *ExpectedEvents[Index], *Playback->Rows[Index]));
			return;
		}
	}
	if (!ExpectedSnapshot.Equals(Playback->Snapshot, ESearchCase::CaseSensitive))
	{
		ClientFailure(TEXT("snapshot expected=") + ExpectedSnapshot);
		return;
	}
	VerifiedMs = Playback->ThroughMs;
	UE_LOG(LogTemp, Display, TEXT("SBOXWIRE CLIENT MATCH run=%s peer=%d through=%d first=%d count=%d"),
		*Playback->Run.ToString(), Playback->Peer, VerifiedMs, Playback->FirstEvent, ExpectedEvents.Num());
	ServerVerifiedSandbox(Playback->Run, VerifiedMs);
}

void ADskSandboxWireController::ServerVerifiedSandbox_Implementation(FGuid RunId, int32 ThroughMs)
{
	if (auto* Mode = GetWorld()->GetAuthGameMode<ADskSandboxWireMode>()) { Mode->Verified(this, RunId, ThroughMs); }
}

void ADskSandboxWireController::ClientFinishSandbox_Implementation(FGuid RunId)
{
	using namespace UE::DreamSkill::Tests::SandboxWire;
	if (!IsWireClient()) { return; }
	if (!Playback || Playback->Run != RunId || VerifiedMs != EndMs) { ClientFailure(TEXT("unexpected close")); return; }
	const int32 Peer = Playback->Peer;
	Playback.Reset();
	UE_LOG(LogTemp, Display, TEXT("SBOXWIRE CLIENT PASS run=%s peer=%d %s"), *RunId.ToString(), Peer, *ExpectedSnapshot);
	GetWorld()->GetNetDriver()->ServerConnection->Close();
	FPlatformMisc::RequestExit(false);
}

void ADskSandboxWireController::EndPlay(const EEndPlayReason::Type Reason)
{
	FCoreDelegates::OnEndFrame.Remove(FrameHandle);
	Playback.Reset();
	Super::EndPlay(Reason);
}

ADskSandboxWireMode::ADskSandboxWireMode(const FObjectInitializer& Init) : Super(Init)
{
	PlayerControllerClass = ADskSandboxWireController::StaticClass();
	bStartPlayersAsSpectators = true;
}

void ADskSandboxWireMode::BeginPlay()
{
	Super::BeginPlay();
	using namespace UE::DreamSkill::Tests::SandboxWire;
	if (!Enabled() || GetNetMode() != NM_DedicatedServer) { return; }
	Deadline = FPlatformTime::Seconds() + 180.;
	Playback = MakeShared<FPlayback>();
	Playback->Run = FGuid::NewGuid();
	Playback->Arm(JoinMs, Script(JoinMs));
	// Drive only after the host world's tick, never nest a sandbox physics tick inside it.
	FrameHandle = FCoreDelegates::OnEndFrame.AddUObject(this, &ADskSandboxWireMode::Pump);
	UE_LOG(LogTemp, Display, TEXT("SBOXWIRE SERVER READY run=%s loopback=1"), *Playback->Run.ToString());
}

void ADskSandboxWireMode::FailProbe(const FString& Reason)
{
	Deadline = 0.;
	UE_LOG(LogTemp, Error, TEXT("SBOXWIRE FAIL server peers=%d verified=%d,%d cause=%s"),
		Peers.Num(), VerifiedMs[0], VerifiedMs[1], *Reason);
	FPlatformMisc::RequestExitWithStatus(false, 1);
}

void ADskSandboxWireMode::PostLogin(APlayerController* NewPlayer)
{
	Super::PostLogin(NewPlayer);
	using namespace UE::DreamSkill::Tests::SandboxWire;
	if (!Deadline) { return; }
	auto* Peer = Cast<ADskSandboxWireController>(NewPlayer);
	if (!Peer || Peer->IsLocalPlayerController() || !Loopback(Peer->GetNetConnection()) ||
		Peers.Num() >= 2 || (Peers.Num() == 1 && VerifiedMs[0] != JoinMs))
	{
		FailProbe(TEXT("expected two loopback clients, second only after LATE_READY"));
		return;
	}
	Peers.Add(Peer);
	UE_LOG(LogTemp, Display, TEXT("SBOXWIRE SERVER JOIN peer=%d at=%d"), Peers.Num(), VerifiedMs[0]);
}

void ADskSandboxWireMode::Logout(AController* Exiting)
{
	if (Deadline && Peers.ContainsByPredicate([Exiting](const auto& Peer) { return Peer.Get() == Exiting; }))
	{
		if (!bSettled) { FailProbe(TEXT("premature disconnect")); }
		else { ++Disconnected; }
	}
	Super::Logout(Exiting);
}

void ADskSandboxWireMode::SendCheckpoint(int32 Index)
{
	SentMs[Index] = Playback->ThroughMs;
	Peers[Index]->ClientCompareSandbox(Playback->Run, Index + 1, Playback->ThroughMs, Playback->Inputs,
		Playback->FirstEvent, Playback->Rows, Playback->Snapshot);
}

void ADskSandboxWireMode::Verified(ADskSandboxWireController* Controller, FGuid RunId, int32 ThroughMs)
{
	using namespace UE::DreamSkill::Tests::SandboxWire;
	if (!Deadline) { return; }
	const int32 Index = Peers.IndexOfByPredicate([Controller](const auto& Peer) { return Peer.Get() == Controller; });
	if (Index == INDEX_NONE || !Loopback(Controller->GetNetConnection()) || RunId != Playback->Run ||
		ThroughMs != SentMs[Index] || ThroughMs <= VerifiedMs[Index])
	{
		FailProbe(TEXT("invalid checkpoint acknowledgment"));
		return;
	}
	VerifiedMs[Index] = ThroughMs;
	UE_LOG(LogTemp, Display, TEXT("SBOXWIRE SERVER VERIFIED run=%s peer=%d through=%d"), *RunId.ToString(), Index + 1, ThroughMs);
	if (Index == 0 && ThroughMs == JoinMs)
	{
		UE_LOG(LogTemp, Display, TEXT("SBOXWIRE SERVER LATE_READY run=%s at=%d"), *RunId.ToString(), ThroughMs);
	}
}

void ADskSandboxWireMode::Pump()
{
	using namespace UE::DreamSkill::Tests::SandboxWire;
	if (!Deadline) { return; }
	if (FPlatformTime::Seconds() > Deadline) { FailProbe(TEXT("timeout")); return; }
	if (bSettled)
	{
		auto* Driver = GetWorld()->GetNetDriver();
		if (Disconnected == 2 && Driver && Driver->ClientConnections.IsEmpty())
		{
			Deadline = 0.;
			UE_LOG(LogTemp, Display, TEXT("SBOXWIRE SERVER PASS run=%s verified=2 disconnected=2 %s"),
				*Playback->Run.ToString(), *Playback->Snapshot);
			Playback.Reset();
			FPlatformMisc::RequestExit(false);
		}
		return;
	}
	if (Peers.IsEmpty()) { return; }
	for (const auto& Peer : Peers)
	{
		auto* Connection = Peer.IsValid() ? Peer->GetNetConnection() : nullptr;
		if (!Loopback(Connection)) { FailProbe(TEXT("connection lost")); return; }
		if (Connection->GetClientWorldPackageName().IsNone()) { return; }
	}
	FString Error;
	if (!Playback->Advance(*GetWorld(), Error)) { FailProbe(Error); return; }
	if (Playback->Snapshot.IsEmpty()) { return; }
	for (int32 Index = 0; Index < Peers.Num(); ++Index)
	{
		if (SentMs[Index] != Playback->ThroughMs) { SendCheckpoint(Index); }
	}
	if (VerifiedMs[0] != Playback->ThroughMs || VerifiedMs[1] != Playback->ThroughMs) { return; }
	if (Playback->ThroughMs == JoinMs)
	{
		Playback->Arm(EndMs, Script(EndMs));
		return;
	}
	bSettled = true;
	for (const auto& Peer : Peers) { Peer->ClientFinishSandbox(Playback->Run); }
}

void ADskSandboxWireMode::EndPlay(const EEndPlayReason::Type Reason)
{
	FCoreDelegates::OnEndFrame.Remove(FrameHandle);
	Deadline = 0.;
	Playback.Reset();
	Super::EndPlay(Reason);
}
