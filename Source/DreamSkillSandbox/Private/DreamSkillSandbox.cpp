// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSandbox.h"
#include "DskSandboxBattle.h"
#include "DskSandboxCamera.h"
#include "DskSandboxScenery.h"
#include "DskSandboxShow.h"
#include "DskSandboxTape.h"
#include "DskSandboxWorlds.h"
#include "DreamSkillDefinition.h"
#include "Camera/CameraTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Sandbox
{
	struct FSession::FImpl
	{
		TWeakObjectPtr<UGameInstance> Host;
		TStrongObjectPtr<UDreamSkillSet> Draft;
		FConfig Config;
		FState State;
		FTape Tape;
		FWorlds Worlds;
		FScenery Arena, Ocean;
		FBattle Battle;
		FCamera Camera;
		FShow Show;
		double Backlog = 0.;
		int32 RefreshFrames = 0;
		bool bOpen = false, bBusy = false, bClosing = false;
		uint64 LastCapture = MAX_uint64;

		void Release()
		{
			bOpen = false;
			State.bReady = false;
			State.bPaused = true;
			if (bBusy) { bClosing = true; return; }
			bClosing = false;
			Show.Stop();
			Camera.Stop();
			Ocean.Stop();
			Arena.Stop();
			Battle.Shutdown();
			Worlds.Stop();
			Backlog = 0.;
			RefreshFrames = 0;
		}

		bool Fail(const FString& Reason)
		{
			State.Error = Reason.IsEmpty() ? FString(TEXT("无法初始化战斗沙盒")) : Reason;
			Release();
			return false;
		}

		bool Begin(bool bReplay, int32 Destination = INDEX_NONE)
		{
			if (bBusy) { return false; }
			Release();
			State = {};
			if (!bReplay) { Tape = {}; }
			Tape.Next = 0;
			State.LengthMs = Tape.History.Num() * 16;
			State.Commands = Tape.Commands.Num();
			State.bReplay = bReplay;
			State.bPaused = !bReplay || Destination != INDEX_NONE;
			State.SeekingMs = Destination;
			State.bRealm = Worlds.UsesRealm();
			State.Status = TEXT("正在创建独立战斗世界");
			FString Reason;
			if (Host.IsStale()) { return Fail(TEXT("原游戏实例已关闭")); }
			if (!Worlds.Start(Host.Get(), Config, Reason)) { return Fail(Reason); }
			bOpen = true;
			return true;
		}

		void Draw(bool bNewSample)
		{
			if (!Camera.Output() || !bOpen || State.Frame.Units.IsEmpty()) { return; }
			FMinimalViewInfo POV = Camera.FrameActors(State.Frame);
			Show.SetMuted(State.bPaused || State.SeekingMs != INDEX_NONE);
			Show.Sample(State.Frame, Battle.ActiveSet(), POV, Camera.Output());
			if (!bOpen) { return; }
			State.Status = Show.Status();
			if (State.Status.IsEmpty()) { State.Status = State.bRealm ? TEXT("DreamRealm · 战场") : TEXT("GamePreview · 战场"); }
			if (bNewSample) { RefreshFrames = 8; }
			if (LastCapture == GFrameCounter) { return; }
			LastCapture = GFrameCounter;
			Camera.Capture(POV, Show.InOcean());
		}

		bool Open()
		{
			FString Reason;
			if (!Worlds.Poll(Reason)) { return Reason.IsEmpty() ? false : Fail(Reason); }
			auto* World = Worlds.Battle();
			if (!Arena.Build(*World, Config, Reason) || !bOpen ||
				(Worlds.Ocean() && !Ocean.BuildOcean(*Worlds.Ocean(), Reason)) ||
				!Battle.Initialize(*World, Config, Draft.Get(), Reason) || !bOpen) { return Fail(Reason); }
			State.Frame = Battle.Frame();
			Arena.Update(State.Frame, Battle.ActiveSet());
			if (!Camera.Create(*World, Worlds.Ocean(), Reason) ||
				(Camera.Output() && !Show.Initialize(Worlds.Game(), *World, Worlds.Ocean(), Reason)))
			{
				return Fail(Reason);
			}
			State.Status = State.bRealm ? TEXT("DreamRealm · 战场") : TEXT("GamePreview · 战场");
			State.bReady = true;
			if (State.SeekingMs == 0) { State.SeekingMs = INDEX_NONE; }
			if (State.SeekingMs == INDEX_NONE) { Draw(true); }
			return true;
		}

		void Advance()
		{
			if (!bOpen || !State.bReady || !State.Error.IsEmpty()) { return; }
			if (State.bReplay && State.Frame.Ms >= State.LengthMs)
			{
				State.bPaused = true;
				return;
			}
			FString Reason;
			if (!Worlds.Advance(Reason))
			{
				if (!Reason.IsEmpty()) { Fail(Reason); }
				return;
			}
			if (!bOpen) { return; }
			while (Tape.Commands.IsValidIndex(Tape.Next) && Tape.Commands[Tape.Next].At == State.Frame.Ms)
			{
				Battle.Input(Tape.Commands[Tape.Next++].Input);
			}
			Battle.Step(16);
			if (!bOpen) { return; }
			State.Frame = Battle.Frame();
			++State.Steps;
			if (!Tape.Verify(State.Frame, Battle.Events(), State.bReplay, Reason))
			{
				State.Error = Reason;
				State.bPaused = true;
				State.SeekingMs = INDEX_NONE;
				Show.Stop();
				return;
			}
			if (!State.bReplay) { State.LengthMs = State.Frame.Ms; }
			Arena.Update(State.Frame, Battle.ActiveSet());
			if (State.SeekingMs != INDEX_NONE && State.Frame.Ms >= State.SeekingMs)
			{
				State.SeekingMs = INDEX_NONE;
				State.bPaused = true;
			}
			if (State.bReplay && State.Frame.Ms >= State.LengthMs) { State.bPaused = true; }
			if (State.SeekingMs != INDEX_NONE)
			{
				State.Status = FString::Printf(TEXT("重放定位  %d / %d ms"), State.Frame.Ms, State.SeekingMs);
				return;
			}
			Draw(true);
		}

		void Update(double Delta, bool bStep)
		{
			if (!bOpen || bBusy) { return; }
			bBusy = true;
			ON_SCOPE_EXIT { bBusy = false; if (bClosing) { Release(); } };
			if (!State.bReady)
			{
				Open();
				return;
			}
			FString Reason;
			if (!Worlds.Poll(Reason)) { Fail(Reason); return; }
			if (!State.Error.IsEmpty()) { return; }
			if (State.SeekingMs != INDEX_NONE || bStep) { Advance(); return; }
			if (!State.bPaused && FMath::IsFinite(Delta))
			{
				Backlog = FMath::Min(.128, Backlog + FMath::Max(0., Delta));
				if (Backlog + 1.e-8 >= .016)
				{
					const int32 Before = State.Steps;
					Advance();
					if (State.Steps > Before) { Backlog = FMath::Max(0., Backlog - .016); }
					return;
				}
			}
			if (RefreshFrames > 0 && State.bPaused) { --RefreshFrames; Draw(false); }
		}
	};

	FSession::FSession(UGameInstance* Host) : Impl(MakeShared<FImpl>()) { Impl->Host = Host; }
	FSession::~FSession() { Stop(); }

	bool FSession::Start(const FConfig& Config, UDreamSkillSet* Draft)
	{
		const auto P = Impl;
		if (P->bBusy) { return false; }
		Stop();
		if (Config.Map > EMap::Level || Config.Enemies < 1 || Config.Enemies > 3 || Config.HeroHP < 1 ||
			Config.EnemyHP < 1 || Config.HeroHP > 9999 || Config.EnemyHP > 9999 || Config.Distance < 100 || Config.Distance > 1200)
		{
			return P->Fail(TEXT("战斗参数越界，请检查敌人数、生命和距离"));
		}
		P->Config = Config;
		if (IsValid(Draft)) { P->Draft.Reset(DuplicateObject<UDreamSkillSet>(Draft, GetTransientPackage())); }
		return P->Begin(false);
	}

	void FSession::Stop()
	{
		const auto P = Impl;
		P->Release();
		if (!P->bBusy)
		{
			P->State = {};
			P->Tape = {};
			P->Draft.Reset();
		}
	}

	void FSession::Tick(double DeltaSeconds) { const auto P = Impl; P->Update(DeltaSeconds, false); }

	void FSession::Input(const FInput& Command)
	{
		auto& P = *Impl;
		if (!P.State.bReady || !P.State.Error.IsEmpty() || P.bBusy || P.State.SeekingMs != INDEX_NONE ||
			Command.Command > ECommand::Target || Command.Axis.ContainsNaN()) { return; }
		if (P.State.bReplay)
		{
			P.Tape.Branch(P.State.Frame.Ms);
			P.State.LengthMs = P.State.Frame.Ms;
			P.State.bReplay = false;
		}
		P.Tape.Commands.Add(FTape::FCommand{P.State.Frame.Ms, Command});
		P.State.Commands = P.Tape.Commands.Num();
	}

	void FSession::Pause(bool bPause)
	{
		if (!Impl->bOpen || Impl->State.SeekingMs != INDEX_NONE || !Impl->State.Error.IsEmpty()) { return; }
		Impl->Backlog = 0.;
		Impl->State.bPaused = bPause;
		Impl->Show.SetMuted(bPause);
	}

	void FSession::SingleStep()
	{
		const auto P = Impl;
		if (!P->State.bReady) { return; }
		Pause(true);
		P->Update(0., true);
	}

	void FSession::Reset() { if (Impl->bOpen) { Impl->Begin(false); } }
	void FSession::Replay() { if (Impl->bOpen && !Impl->Tape.History.IsEmpty()) { Impl->Begin(true); } }
	void FSession::Seek(int32 Ms)
	{
		if (Impl->bOpen && !Impl->Tape.History.IsEmpty()) { Impl->Begin(true, FMath::Clamp(Ms, 0, Impl->State.LengthMs) / 16 * 16); }
	}

	const FState& FSession::State() const { return Impl->State; }
	const TArray<FEvent>& FSession::Events() const { return Impl->Battle.Events(); }
	UTextureRenderTarget2D* FSession::Output() const { return Impl->Camera.Output(); }
	UWorld* FSession::World() const { return Impl->Worlds.Battle(); }
	bool FSession::SaveTrace(FString& Filename) const
	{
		return Impl->State.bReady && Impl->Tape.Write(Impl->Config, Impl->State, Events(),
			Impl->Draft ? Impl->Draft->Fingerprint : FString(), Filename);
	}
}
