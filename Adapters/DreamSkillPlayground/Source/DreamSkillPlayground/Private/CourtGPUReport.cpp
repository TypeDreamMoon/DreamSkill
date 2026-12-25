// Copyright DreamMoon. All Rights Reserved.

#include "CourtGPUProbe.h"

#if !UE_BUILD_SHIPPING
#include "DreamCourt.h"
#include "DynamicRHI.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"

bool FCourtGPUProbe::Write(const ADreamCourtMode& Court, const TCHAR* Failure) const
{
	FString Text;
	const auto W = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	const bool bComplete = !Failure && !bTruncated && ViewportSize.X > 0 && ViewportSize.Y > 0 &&
		(!Court.bCinema || (Returns[0].IsSet() && Returns[1].IsSet()));
	W->WriteObjectStart();
	W->WriteValue(TEXT("schema"), TEXT("DreamSkill.CourtGPU.1"));
	W->WriteValue(TEXT("tier"), Tier);
	W->WriteValue(TEXT("probePassed"), bComplete);
	W->WriteValue(TEXT("failure"), Failure ? Failure : TEXT(""));
	W->WriteValue(TEXT("truncated"), bTruncated);
	W->WriteValue(TEXT("cinema"), Court.bCinema);
	W->WriteValue(TEXT("cooked"), FPlatformProperties::RequiresCookedData());
	W->WriteValue(TEXT("rhi"), GDynamicRHI->GetName());
	W->WriteValue(TEXT("adapter"), GRHIAdapterName);
	W->WriteValue(TEXT("viewportWidth"), ViewportSize.X);
	W->WriteValue(TEXT("viewportHeight"), ViewportSize.Y);
	W->WriteValue(TEXT("fixedStep"), FApp::UseFixedTimeStep());
	if (FApp::UseFixedTimeStep()) { W->WriteValue(TEXT("fixedStepMs"), FApp::GetFixedDeltaTime() * 1000.); }
	W->WriteValue(TEXT("fieldWarmupFrames"), FieldFrames);
	W->WriteValue(TEXT("fieldWarmupMs"), FieldWallMs);
	W->WriteValue(TEXT("fieldPeakOutstandingPSOs"), PeakOutstanding);
	W->WriteValue(TEXT("frames"), Samples.Num());
	W->WriteValue(TEXT("novaHits"), Court.Events.FindRef(TEXT("NovaHit")));
	W->WriteValue(TEXT("executionHits"), Court.Events.FindRef(TEXT("ExecutionHit")));
	W->WriteValue(TEXT("scope"), TEXT("Process frame observations on the game thread. Wall is tick-to-tick, including stalls. "
		"CPU times are latest per-thread busy times and overlap. GPU times are newly arrived whole-frame timings, "
		"asynchronous with unknown frame latency. Phase labels are observation times, not GPU pass attribution. "
		"VRAM is driver-reported local usage and budget. Output bytes are estimated RGBA8 color bytes only. "
		"Missing metrics are null or empty. Adjacent frames can have different numbers of GPU completions."));
	W->WriteArrayStart(TEXT("returns"));
	for (int32 I = 0; I < 2; ++I)
	{
		if (!Returns[I].IsSet()) { continue; }
		const auto& R = Returns[I].GetValue();
		W->WriteObjectStart();
		W->WriteValue(TEXT("hero"), I ? TEXT("Sol") : TEXT("Lyra"));
		W->WriteValue(TEXT("width"), R.Size.X);
		W->WriteValue(TEXT("height"), R.Size.Y);
		W->WriteValue(TEXT("peakOutputBytes"), R.PeakBytes);
		W->WriteValue(TEXT("remainingOutputBytes"), R.Bytes);
		W->WriteValue(TEXT("remainingReservedBytes"), R.ReservedBytes);
		W->WriteValue(TEXT("limitBytes"), R.BudgetLimitBytes);
		W->WriteValue(TEXT("budgetReason"), R.BudgetReason.ToString());
		W->WriteValue(TEXT("pressure"), R.bUnderPressure);
		W->WriteValue(TEXT("pressureMs"), R.BudgetMs);
		W->WriteValue(TEXT("lowBudget"), R.bLowBudget);
		W->WriteValue(TEXT("budgetDenied"), R.bBudgetDenied);
		W->WriteValue(TEXT("timedOut"), R.bTimedOut);
		W->WriteValue(TEXT("fallback"), R.bFallback);
		W->WriteValue(TEXT("reason"), R.Reason);
		if (R.ReadyMs > 0) { W->WriteValue(TEXT("readyWallMs"), R.ReadyMs); }
		else { W->WriteNull(TEXT("readyWallMs")); }
		if (R.ShowAtMs >= 0) { W->WriteValue(TEXT("showActionMs"), R.ShowAtMs); }
		else { W->WriteNull(TEXT("showActionMs")); }
		W->WriteValue(TEXT("shows"), R.Shows);
		W->WriteValue(TEXT("hides"), R.Hides);
		W->WriteValue(TEXT("matched"), R.bMatched);
		W->WriteValue(TEXT("released"), R.bReleased);
		W->WriteValue(TEXT("captures"), R.Captures);
		W->WriteValue(TEXT("rejected"), R.Rejected);
		W->WriteObjectEnd();
	}
	W->WriteArrayEnd();

	auto Metric = [&W](const TCHAR* Name, double Value)
	{
		if (Value > 0.) { W->WriteValue(Name, Value); }
		else { W->WriteNull(Name); }
	};
	int32 GPUCount = 0, Disjoint = 0, VRAMCount = 0;
	W->WriteArrayStart(TEXT("samples"));
	for (const auto& S : Samples)
	{
		W->WriteObjectStart();
		W->WriteValue(TEXT("frame"), S.Frame);
		W->WriteValue(TEXT("gameFrame"), S.GameFrame);
		W->WriteValue(TEXT("beat"), S.Beat);
		W->WriteValue(TEXT("hero"), S.bLance ? TEXT("Sol") : TEXT("Lyra"));
		W->WriteValue(TEXT("action"), S.Move.ToString());
		W->WriteValue(TEXT("actionMs"), S.ActionMs);
		W->WriteValue(TEXT("withinSpaceWindow"), S.bWithin);
		W->WriteValue(TEXT("realmShown"), S.bShown);
		W->WriteValue(TEXT("outputBytes"), S.Output);
		W->WriteValue(TEXT("reservedBytes"), S.Reserved);
		Metric(TEXT("wallMs"), S.WallMs);
		Metric(TEXT("gameMs"), S.GameMs);
		Metric(TEXT("renderMs"), S.RenderMs);
		Metric(TEXT("rhiMs"), S.RHIMs);
		W->WriteArrayStart(TEXT("gpuMs"));
		for (const double Value : S.GPU) { W->WriteValue(Value); }
		W->WriteArrayEnd();
		W->WriteValue(TEXT("gpuHistoryOverrun"), S.bDisjoint);
		if (S.BudgetLocal)
		{
			W->WriteValue(TEXT("usedLocalBytes"), S.UsedLocal);
			W->WriteValue(TEXT("budgetLocalBytes"), S.BudgetLocal);
			++VRAMCount;
		}
		else { W->WriteNull(TEXT("usedLocalBytes")); W->WriteNull(TEXT("budgetLocalBytes")); }
		W->WriteObjectEnd();
		GPUCount += S.GPU.Num();
		Disjoint += S.bDisjoint;
	}
	W->WriteArrayEnd();
	W->WriteValue(TEXT("gpuCompletions"), GPUCount);
	W->WriteValue(TEXT("gpuHistoryOverruns"), Disjoint);
	W->WriteValue(TEXT("memoryObservations"), VRAMCount);

	auto Summary = [&W](const TCHAR* Name, TArray<double>& Values)
	{
		W->WriteObjectStart(Name);
		W->WriteValue(TEXT("count"), Values.Num());
		if (!Values.IsEmpty())
		{
			Values.Sort();
			W->WriteValue(TEXT("p50"), Values[(Values.Num() - 1) / 2]);
			W->WriteValue(TEXT("p95"), Values[(Values.Num() * 95 - 1) / 100]);
			W->WriteValue(TEXT("max"), Values.Last());
		}
		W->WriteObjectEnd();
	};
	auto Summarize = [&](const TCHAR* Name, auto Accept)
	{
		TArray<double> Wall, GT, RT, RHI, GPU, Local;
		int32 Shown = 0;
		for (const auto& S : Samples)
		{
			if (!Accept(S)) { continue; }
			Shown += S.bShown;
			if (S.WallMs > 0.) { Wall.Add(S.WallMs); }
			if (S.GameMs > 0.) { GT.Add(S.GameMs); }
			if (S.RenderMs > 0.) { RT.Add(S.RenderMs); }
			if (S.RHIMs > 0.) { RHI.Add(S.RHIMs); }
			GPU.Append(S.GPU);
			if (S.BudgetLocal) { Local.Add(double(S.UsedLocal)); }
		}
		W->WriteObjectStart(Name);
		W->WriteValue(TEXT("realmShownFrames"), Shown);
		Summary(TEXT("wallMs"), Wall);
		Summary(TEXT("gameMs"), GT);
		Summary(TEXT("renderMs"), RT);
		Summary(TEXT("rhiMs"), RHI);
		Summary(TEXT("gpuMs"), GPU);
		Summary(TEXT("usedLocalBytes"), Local);
		W->WriteObjectEnd();
	};
	W->WriteObjectStart(TEXT("summary"));
	Summarize(TEXT("all"), [](const FSample&) { return true; });
	Summarize(TEXT("firstWindow"), [](const FSample& S) { return S.bWithin && S.Beat == 1; });
	Summarize(TEXT("secondWindow"), [](const FSample& S) { return S.bWithin && S.Beat == 5; });
	Summarize(TEXT("execution"), [](const FSample& S) { return S.Move == TEXT("Execute"); });
	W->WriteObjectEnd();
	W->WriteObjectEnd();
	if (!W->Close() || !FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
		&IFileManager::Get(), FILEWRITE_NoReplaceExisting)) { return false; }
	UE_LOG(LogTemp, Display, TEXT("DSKGPU %s tier=%s frames=%d gpu=%d overrun=%d memory=%d"),
		bComplete ? TEXT("PASS") : TEXT("PARTIAL"), *Tier, Samples.Num(), GPUCount, Disjoint, VRAMCount);
	return bComplete;
}
#endif
