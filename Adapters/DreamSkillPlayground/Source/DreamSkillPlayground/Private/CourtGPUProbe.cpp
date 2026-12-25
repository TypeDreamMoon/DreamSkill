// Copyright DreamMoon. All Rights Reserved.

#include "CourtGPUProbe.h"

#if !UE_BUILD_SHIPPING
#include "DreamCourt.h"
#include "DreamSkillDefinition.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "ShaderPipelineCache.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "DynamicRHI.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderTimer.h"
#include "UnrealClient.h"

bool FCourtGPUProbe::FieldReady(ADreamCourtMode& Court)
{
	// Only the unattended benchmark can request a warm battlefield. No cut, skill,
	// realm request or gameplay timer is running yet. The world keeps rendering.
	if (!Court.bProbe || !Court.bCinema || !FApp::IsUnattended() || !FParse::Param(FCommandLine::Get(), TEXT("DreamSkillWarmField"))) { return true; }
	if (!Court.GPUProbe)
	{
		FString Path;
		if (!FParse::Value(FCommandLine::Get(), TEXT("DreamSkillGPUReport="), Path)) { return true; }
		Court.GPUProbe = MakeShared<FCourtGPUProbe>();
		Court.GPUProbe->FieldStart = FPlatformTime::Seconds();
	}
	auto& Probe = *Court.GPUProbe;
	++Probe.FieldFrames;
	const uint32 Outstanding = FShaderPipelineCache::NumPrecompilesRemaining();
	Probe.PeakOutstanding = FMath::Max(Probe.PeakOutstanding, Outstanding);
	bool bReady = Outstanding == 0;
#if UE_WITH_PSO_PRECACHING
	for (const auto* Actor : {Court.Hero.Get(), Court.Boss.Get()})
	{
		bReady &= !Actor->GetMesh()->IsPSOPrecaching() && !Actor->Weapon->IsPSOPrecaching();
	}
#endif
	Probe.ReadyFrames = bReady ? Probe.ReadyFrames + 1 : 0;
	Probe.FieldWallMs = (FPlatformTime::Seconds() - Probe.FieldStart) * 1000.;
	if (Probe.FieldWallMs > 60000.)
	{
		UE_LOG(LogTemp, Error, TEXT("DSKGPU FAIL battlefield warmup timed out, remaining=%u"), Outstanding);
		Court.bProbe = false;
		FPlatformMisc::RequestExitWithStatus(false, 44);
		return false;
	}
	if (Probe.ReadyFrames < 3) { return false; }
	UE_LOG(LogTemp, Display, TEXT("DSKGPU field ready wallMs=%.3f frames=%d peakOutstanding=%u"),
		Probe.FieldWallMs, Probe.FieldFrames, Probe.PeakOutstanding);
	return true;
}

bool FCourtGPUProbe::Tick(ADreamCourtMode& Court, const FDreamSkillSpaceStatus& Space)
{
	if (Court.Frame == 1)
	{
		FString Path;
		if (!FParse::Value(FCommandLine::Get(), TEXT("DreamSkillGPUReport="), Path)) { return true; }
		FString Tier;
		if (!FParse::Value(FCommandLine::Get(), TEXT("DreamSkillGPUTier="), Tier)) { Tier = TEXT("Full"); }
		const bool bControlledFallback = Tier == TEXT("Field") || Tier == TEXT("Late");
		const bool bValidTier = bControlledFallback || Tier == TEXT("Auto") || Tier == TEXT("Full") || Tier == TEXT("Low");
		if (!bValidTier || !GDynamicRHI || !FApp::CanEverRender() || FPaths::IsRelative(Path) || !Path.EndsWith(TEXT(".json"))
			|| FPaths::FileExists(Path) || !IFileManager::Get().DirectoryExists(*FPaths::GetPath(Path))
			|| (bControlledFallback && (!Court.bCinema || FParse::Param(FCommandLine::Get(), TEXT("DreamCourtStress")))))
		{
			UE_LOG(LogTemp, Error, TEXT("DSKGPU FAIL use a rendered game and a new absolute .json path in an existing directory. "
				"Field/Late need -DreamCourtCinema without -DreamCourtStress. Tier=%s"), *Tier);
			Court.bProbe = false;
			FPlatformMisc::RequestExitWithStatus(false, 44);
			return false;
		}
		auto& Report = Court.GPUProbe;
		if (!Report) { Report = MakeShared<FCourtGPUProbe>(); }
		if (FParse::Value(FCommandLine::Get(), TEXT("DreamSkillTraceSnapshot="), Report->SnapshotPath))
		{
			const auto& File = Report->SnapshotPath;
			if (!FApp::IsUnattended() || !FPlatformProperties::RequiresCookedData() || FTraceAuxiliary::IsConnected() ||
				FPaths::IsRelative(File) || !File.EndsWith(TEXT(".utrace")) ||
				FPaths::FileExists(File) || !FPaths::DirectoryExists(FPaths::GetPath(File)))
			{
				UE_LOG(LogTemp, Error, TEXT("DSKGPU FAIL snapshot requires a fresh trace in a dedicated cooked probe."));
				Court.bProbe = false;
				FPlatformMisc::RequestExitWithStatus(false, 44);
				return false;
			}
			// Record the measured interval in the tail buffer without starting a live file connection.
			FTraceAuxiliary::EnableChannels(TEXT("cpu,frame,bookmark,gpu"));
		}
		Report->Path = MoveTemp(Path);
		Report->Tier = MoveTemp(Tier);
		Report->Samples.Reserve(Court.bCinema ? 1200 : 2400);
		UE_LOG(LogTemp, Display, TEXT("DSKGPU recording tier=%s rhi=%s"), *Report->Tier, GDynamicRHI->GetName());
	}
	if (Court.GPUProbe) { Court.GPUProbe->Observe(Court, Space); }
	return true;
}

void FCourtGPUProbe::Observe(const ADreamCourtMode& Court, const FDreamSkillSpaceStatus& Space)
{
	if (Samples.Num() >= 16384) { bTruncated = true; return; }
	const double Now = FPlatformTime::Seconds();
	auto& S = Samples.AddDefaulted_GetRef();
	S.GameFrame = GFrameCounter;
	S.Frame = Court.Frame;
	S.Beat = Court.Beat;
	S.WallMs = Previous > 0 ? (Now - Previous) * 1000. : 0.;
	Previous = Now;
	if (ViewportSize.X == 0)
	{
		auto* Client = Court.GetWorld()->GetGameViewport();
		if (Client && Client->Viewport) { ViewportSize = Client->Viewport->GetSizeXY(); }
	}

	const auto& Fighter = *Court.Hero;
	S.bLance = Fighter.bLance;
	S.Move = Fighter.Move;
	S.ActionMs = FMath::FloorToInt(Fighter.Local);
	if (S.Move == TEXT("Ultimate") && Fighter.Action)
	{
		const auto& Spec = Fighter.Action->Space;
		S.bWithin = Spec.bEnabled && S.ActionMs >= Spec.EnterMs && S.ActionMs < Spec.ReturnMs;
		S.bShown = Space.bShown;
		S.Output = Space.Bytes;
		S.Reserved = Space.ReservedBytes;
	}
	if (Samples.Num() > 1)
	{
		S.GameMs = FPlatformTime::ToMilliseconds(GGameThreadTime);
		S.RenderMs = FPlatformTime::ToMilliseconds(GRenderThreadTime);
		S.RHIMs = FPlatformTime::ToMilliseconds(GRHIThreadTime);
	}
	// UE publishes completions asynchronously. Drain each timing just once. The first
	// drain discards frames from loading screens and startup before the game was ready.
	for (int32 N = 0; N < 16; ++N)
	{
		uint64 Cycles = 0;
		const auto State = History.PopFrameCycles(Cycles);
		if (State == FRHIGPUFrameTimeHistory::EResult::Empty) { break; }
		if (Samples.Num() == 1) { continue; }
		S.bDisjoint |= State == FRHIGPUFrameTimeHistory::EResult::Disjoint;
		if (Cycles) { S.GPU.Add(FPlatformTime::ToMilliseconds64(Cycles)); }
	}
	// Get the driver's published process working set. A texture pool byte count or
	// the requested output resolution alone cannot measure total device memory use.
	FRHIMemoryStats Memory;
	RHIGetMemoryStats(Memory);
	S.UsedLocal = Memory.UsedLocal;
	S.BudgetLocal = Memory.BudgetLocal;
}

bool FCourtGPUProbe::ExpectedFallback(const FDreamSkillSpaceStatus& Space) const
{
	if (!Space.bFallback || Space.Shows != 0 || Space.Hides != 0) { return false; }
	if (Tier == TEXT("Field")) { return Space.bBudgetDenied && !Space.bTimedOut; }
	if (Tier == TEXT("Late")) { return Space.bTimedOut && !Space.bBudgetDenied; }
	return Tier == TEXT("Auto") && (Space.bBudgetDenied || Space.bTimedOut);
}

bool FCourtGPUProbe::VerifyReturn(bool bLance, const FDreamSkillSpaceStatus& Space)
{
	Returns[int32(bLance)] = Space;
	if (!Space.bReleased || Space.bShown || Space.Bytes || Space.ReservedBytes) { return false; }
	if (Space.bFallback) { return ExpectedFallback(Space); }
	if (Tier == TEXT("Field") || Tier == TEXT("Late") || Space.Shows != 1 || Space.Hides != 1 || !Space.bMatched) { return false; }
	if (Tier != TEXT("Auto") && Space.bLowBudget != (Tier == TEXT("Low"))) { return false; }
	const FIntPoint Expected = Space.bLowBudget ? FIntPoint(800, 450) : FIntPoint(1600, 900);
	return Space.Size == Expected && Space.PeakBytes == int64(Expected.X) * Expected.Y * 4;
}

bool FCourtGPUProbe::Finish(ADreamCourtMode& Court, const TCHAR* Failure)
{
	if (!Court.GPUProbe) { return true; }
	const auto Probe = MoveTemp(Court.GPUProbe);
	bool bSaved = true;
	if (!Probe->SnapshotPath.IsEmpty())
	{
		bSaved = !FPaths::FileExists(Probe->SnapshotPath) && FTraceAuxiliary::WriteSnapshot(*Probe->SnapshotPath);
		FTraceAuxiliary::DisableChannels(TEXT("cpu,frame,bookmark,gpu"));
	}
	if (Probe->Write(Court, Failure) && bSaved) { return true; }
	UE_LOG(LogTemp, Error, TEXT("DSKGPU FAIL tier=%s frames=%d"), *Probe->Tier, Probe->Samples.Num());
	if (!Failure)
	{
		Court.bProbe = false;
		FPlatformMisc::RequestExitWithStatus(false, 44);
	}
	return false;
}
#endif
