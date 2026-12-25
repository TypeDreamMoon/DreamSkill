// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillProfiler.h"
#include "DreamSkillEffectProfile.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonWriter.h"

DEFINE_STAT(STAT_DreamSkillDispatch);
DEFINE_STAT(STAT_DreamSkillExecution);
DEFINE_STAT(STAT_DreamSkillRouting);
DEFINE_STAT(STAT_DreamSkillAnimation);
DEFINE_STAT(STAT_DreamSkillCollision);
DEFINE_STAT(STAT_DreamSkillProjectile);
DEFINE_STAT(STAT_DreamSkillPresentation);
DEFINE_STAT(STAT_DreamSkillRealm);
DEFINE_STAT(STAT_DreamSkillResources);
DEFINE_STAT(STAT_DreamSkillNetwork);

namespace UE::DreamSkill::Profiling
{
	DEFINE_LOG_CATEGORY_STATIC(LogSkillProfiler, Log, All);

	namespace
	{
		struct FBucket : FHotspot
		{
			uint64 FrameOrdinal = 0;
			uint32 FrameCalls = 0;
		};

		struct FStream
		{
			uint64 Next = 0, Token = 0, Count = 0, Unattributed = 0;
			FScope* Active = nullptr;
			uint64 Boundary = 0;
			uint64 InitialMemory = 0, FinalMemory = 0;
			FFrame Current;
			TArray<FFrame> History;
			TMap<FName, FBucket> Keys[PhaseCount];
			int32 NumKeys = 0;
			FDelegateHandle FrameHook;
			FEffectProfile::FChanged ToggleFX;
			TMap<FName, FEffectSample> Effects;
			uint64 MissedFX = 0;
			void Flush()
			{
				const uint64 Now = FPlatformTime::Cycles64();
				Current.IntervalMs = FPlatformTime::ToMilliseconds64(Now - Boundary);
				Boundary = Now;
				Current.Number = GFrameCounter;
				if (History.Num() < FRecorder::Capacity) { History.Add(Current); }
				else { History[Count % FRecorder::Capacity] = Current; }
				++Count;
				Current = {};
			}
		};
		FStream Stream;
	}

	FEffectProfile::FChanged& FEffectProfile::OnChanged() { return Stream.ToggleFX; }

	bool FEffectProfile::Observe(uint64 Recording, FName System)
	{
		if (!Recording || Recording != FRecorder::Recording() || System.IsNone()) { return false; }
		auto* Item = Stream.Effects.Find(System);
		if (!Item)
		{
			if (Stream.Effects.Num() >= FRecorder::MaxHotspots) { ++Stream.MissedFX; return false; }
			Item = &Stream.Effects.Add(System);
			Item->System = System;
		}
		++Item->Observations;
		return true;
	}

	void FEffectProfile::Dispatch(uint64 Recording, FName System, uint64 Microseconds)
	{
		if (!Recording || Recording != FRecorder::Recording()) { return; }
		if (auto* Item = Stream.Effects.Find(System))
		{
			++Item->Dispatches;
			Item->TotalUs += Microseconds;
			Item->PeakUs = FMath::Max(Item->PeakUs, Microseconds);
		}
	}

	void FEffectProfile::Read(TArray<FEffectSample>& Out, uint64& Dropped)
	{
		Out.Reset();
		Dropped = 0;
		if (!IsInGameThread()) { return; }
		Dropped = Stream.MissedFX;
		Stream.Effects.GenerateValueArray(Out);
		Out.Sort([](const FEffectSample& A, const FEffectSample& B)
		{
			if (A.TotalUs != B.TotalUs) { return A.TotalUs > B.TotalUs; }
			if (A.Dispatches != B.Dispatches) { return A.Dispatches > B.Dispatches; }
			return A.System.LexicalLess(B.System);
		});
	}

	FString FRecorder::Name(EPhase Phase)
	{
		static const TCHAR* Labels[] = {TEXT("Dispatch"), TEXT("Execution"), TEXT("Routing"), TEXT("Animation"), TEXT("Collision"), TEXT("Projectile"), TEXT("Presentation"), TEXT("Realm"), TEXT("Resources"), TEXT("Network")};
		static_assert(UE_ARRAY_COUNT(Labels) == PhaseCount);
		return int32(Phase) < PhaseCount ? Labels[int32(Phase)] : TEXT("Unknown");
	}

	FScope::FScope(EPhase InPhase, FName InKey) : Phase(InPhase), Key(InKey)
	{
#if !UE_BUILD_SHIPPING
		if (!IsInGameThread() || !Stream.Token || int32(InPhase) >= PhaseCount) { return; }
		Parent = Stream.Active;
		Stream.Active = this;
		Session = Stream.Token;
		Start = FPlatformTime::Cycles64();
#endif
	}

	FScope::~FScope()
	{
#if !UE_BUILD_SHIPPING
		if (!Session || Session != Stream.Token) { return; }
		const uint64 Elapsed = FPlatformTime::Cycles64() - Start;
		Stream.Active = Parent;
		if (Parent) { Parent->Nested += Elapsed; }
		const double Self = FPlatformTime::ToMilliseconds64(Elapsed - FMath::Min(Elapsed, Nested));
		const int32 Index = int32(Phase);
		auto& Sample = Stream.Current.Phases[Index];
		++Sample.Calls;
		Sample.SelfMs += Self;
		Sample.PeakSelfMs = FMath::Max(Sample.PeakSelfMs, Self);
		Stream.Current.TotalSelfMs += Self;
		if (!Key.IsNone())
		{
			auto* Item = Stream.Keys[Index].Find(Key);
			if (!Item && Stream.NumKeys < FRecorder::MaxHotspots)
			{
				Item = &Stream.Keys[Index].Add(Key);
				Item->Key = Key;
				Item->Phase = Phase;
				++Stream.NumKeys;
			}
			if (!Item) { ++Stream.Unattributed; return; }
			if (Item->FrameOrdinal != Stream.Count)
			{
				Item->FrameOrdinal = Stream.Count;
				Item->FrameCalls = 0;
			}
			if (++Item->FrameCalls > Item->MaxCallsPerFrame)
			{
				Item->MaxCallsPerFrame = Item->FrameCalls;
				Item->BusiestFrame = GFrameCounter;
			}
			if (!Item->Calls || Self > Item->PeakSelfMs) { Item->PeakFrame = GFrameCounter; }
			++Item->Calls;
			Item->SelfMs += Self;
			Item->PeakSelfMs = FMath::Max(Item->PeakSelfMs, Self);
		}
#endif
	}

	uint64 FRecorder::Begin()
	{
#if !UE_BUILD_SHIPPING
		if (!IsInGameThread() || Stream.Token) { return 0; }
		Stream.Token = ++Stream.Next;
		Stream.Count = 0;
		Stream.NumKeys = 0;
		Stream.Unattributed = 0;
		Stream.Effects.Reset();
		Stream.MissedFX = 0;
		Stream.ToggleFX.Broadcast(Stream.Token);
		Stream.History.Reset(Capacity);
		Stream.Current = {};
		Stream.InitialMemory = Stream.FinalMemory = FPlatformMemory::GetStats().UsedPhysical;
		for (auto& Keys : Stream.Keys) { Keys.Reset(); }
		Stream.Boundary = FPlatformTime::Cycles64();
		Stream.FrameHook = FCoreDelegates::OnEndFrame.AddLambda([] { if (Stream.Token) { Stream.Flush(); } });
		return Stream.Token;
#else
		return 0;
#endif
	}

	bool FRecorder::End(uint64 Id)
	{
		if (!IsInGameThread() || !Id || Stream.Token != Id) { return false; }
		FCoreDelegates::OnEndFrame.Remove(Stream.FrameHook);
		Stream.FrameHook.Reset();
		for (const auto& Sample : Stream.Current.Phases)
		{
			if (Sample.Calls) { Stream.Flush(); break; }
		}
		Stream.FinalMemory = FPlatformMemory::GetStats().UsedPhysical;
		Stream.Token = 0;
		Stream.Active = nullptr;
		Stream.ToggleFX.Broadcast(0);
		return true;
	}

	uint64 FRecorder::Recording() { return IsInGameThread() ? Stream.Token : 0; }

	void FRecorder::Read(TArray<FFrame>& Frames, TArray<FHotspot>& Hotspots, uint64& TotalFrames, uint64& Unattributed)
	{
		Frames.Reset();
		Hotspots.Reset();
		TotalFrames = Unattributed = 0;
		if (!IsInGameThread()) { return; }
		TotalFrames = Stream.Count;
		Unattributed = Stream.Unattributed;
		const int32 Num = Stream.History.Num();
		Frames.Reserve(Num);
		for (int32 I = 0; I < Num; ++I) { Frames.Add(Stream.History[(Stream.Count - Num + I) % Capacity]); }
		for (const auto& Keys : Stream.Keys)
		{
			for (const auto& Pair : Keys) { Hotspots.Add(Pair.Value); }
		}
		Hotspots.Sort([](const FHotspot& A, const FHotspot& B)
		{
			if (A.SelfMs != B.SelfMs) { return A.SelfMs > B.SelfMs; }
			if (A.Phase != B.Phase) { return A.Phase < B.Phase; }
			return A.Key.LexicalLess(B.Key);
		});
	}

	bool FRecorder::Export(const FString& NewJsonPath)
	{
		if (!IsInGameThread() || !Stream.Count || !NewJsonPath.EndsWith(TEXT(".json")) || FPaths::FileExists(NewJsonPath)) { return false; }
		TArray<FFrame> Frames;
		TArray<FHotspot> Hotspots;
		uint64 Total = 0, Dropped = 0;
		Read(Frames, Hotspots, Total, Dropped);
		FString Text;
		auto W = TJsonWriterFactory<>::Create(&Text);
		W->WriteObjectStart();
		W->WriteValue(TEXT("schema"), TEXT("DreamSkill.Profile.1"));
		W->WriteValue(TEXT("thread"), TEXT("GameThread"));
		W->WriteValue(TEXT("scope"), TEXT("Process. Self times exclude nested DreamSkill scopes. Frame intervals are wall time."));
		W->WriteValue(TEXT("processResidentStartBytes"), Stream.InitialMemory);
		W->WriteValue(TEXT("processResidentEndBytes"), Stream.Token ? uint64(FPlatformMemory::GetStats().UsedPhysical) : Stream.FinalMemory);
		W->WriteValue(TEXT("closedFrames"), Total);
		W->WriteValue(TEXT("retainedFrames"), Frames.Num());
		W->WriteValue(TEXT("unattributedCalls"), Dropped);
		TArray<FEffectSample> Effects;
		uint64 SkippedEffects = 0;
		FEffectProfile::Read(Effects, SkippedEffects);
		W->WriteValue(TEXT("untrackedEffectSamples"), SkippedEffects);
		W->WriteValue(TEXT("effectScope"), TEXT("Niagara GPU simulation dispatches received for tracked components. Excludes raster, CPU simulation and unattributed packets."));
		W->WriteArrayStart(TEXT("effects"));
		for (const auto& FX : Effects)
		{
			W->WriteObjectStart();
			W->WriteValue(TEXT("system"), FX.System.ToString());
			W->WriteValue(TEXT("observations"), FX.Observations);
			W->WriteValue(TEXT("dispatches"), FX.Dispatches);
			if (FX.Dispatches)
			{
				W->WriteValue(TEXT("totalGpuUs"), FX.TotalUs);
				W->WriteValue(TEXT("peakDispatchUs"), FX.PeakUs);
			}
			W->WriteObjectEnd();
		}
		W->WriteArrayEnd();
		W->WriteArrayStart(TEXT("frames"));
		for (const auto& Frame : Frames)
		{
			W->WriteObjectStart();
			W->WriteValue(TEXT("frame"), Frame.Number);
			W->WriteValue(TEXT("intervalMs"), Frame.IntervalMs);
			W->WriteValue(TEXT("totalSelfMs"), Frame.TotalSelfMs);
			W->WriteObjectStart(TEXT("stages"));
			for (int32 I = 0; I < PhaseCount; ++I)
			{
				const FSample& Row = Frame.Phases[I];
				if (!Row.Calls) { continue; }
				W->WriteObjectStart(Name(EPhase(I)));
				W->WriteValue(TEXT("calls"), Row.Calls);
				W->WriteValue(TEXT("selfMs"), Row.SelfMs);
				W->WriteValue(TEXT("peakCallSelfMs"), Row.PeakSelfMs);
				W->WriteObjectEnd();
			}
			W->WriteObjectEnd();
			W->WriteObjectEnd();
		}
		W->WriteArrayEnd();
		W->WriteArrayStart(TEXT("sessionHotspots"));
		for (const auto& Hot : Hotspots)
		{
			W->WriteObjectStart();
			W->WriteValue(TEXT("phase"), Name(Hot.Phase));
			W->WriteValue(TEXT("key"), Hot.Key.ToString());
			W->WriteValue(TEXT("calls"), Hot.Calls);
			W->WriteValue(TEXT("selfMs"), Hot.SelfMs);
			W->WriteValue(TEXT("peakCallSelfMs"), Hot.PeakSelfMs);
			W->WriteValue(TEXT("peakFrame"), Hot.PeakFrame);
			W->WriteValue(TEXT("maxCallsPerFrame"), Hot.MaxCallsPerFrame);
			W->WriteValue(TEXT("busiestFrame"), Hot.BusiestFrame);
			W->WriteObjectEnd();
		}
		W->WriteArrayEnd();
		W->WriteObjectEnd();
		W->Close();
		return FFileHelper::SaveStringToFile(Text, *NewJsonPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
			&IFileManager::Get(), FILEWRITE_NoReplaceExisting);
	}

#if !UE_BUILD_SHIPPING
	namespace
	{
		uint64 ConsoleSession = 0;
		static void Start()
		{
			if (!ConsoleSession) { ConsoleSession = FRecorder::Begin(); }
			UE_LOG(LogSkillProfiler, Display, TEXT("DreamSkill recorder %s"),
				ConsoleSession ? TEXT("active") : TEXT("owned by another tool"));
		}
		static void Stop()
		{
			if (ConsoleSession && FRecorder::End(ConsoleSession))
			{
				UE_LOG(LogSkillProfiler, Display, TEXT("DreamSkill recorder stopped after %llu frames"), Stream.Count);
			}
			ConsoleSession = 0;
		}
		static void Dump()
		{
			const FString Folder = FPaths::ProjectSavedDir() / TEXT("DreamSkill/Profiles");
			const FString File = Folder / (FGuid::NewGuid().ToString() + TEXT(".json"));
			if (IFileManager::Get().MakeDirectory(*Folder, true) && FRecorder::Export(File))
			{
				UE_LOG(LogSkillProfiler, Display, TEXT("Saved capture %s"), *File);
			}
			else { UE_LOG(LogSkillProfiler, Warning, TEXT("No completed DreamSkill frames or output unavailable.")); }
		}
		FAutoConsoleCommand CommandStart(TEXT("DreamSkill.Profile.Start"), TEXT("Start bounded game-thread capture."), FConsoleCommandDelegate::CreateStatic(&Start));
		FAutoConsoleCommand CommandStop(TEXT("DreamSkill.Profile.Stop"), TEXT("Stop the console-owned capture."), FConsoleCommandDelegate::CreateStatic(&Stop));
		FAutoConsoleCommand CommandDump(TEXT("DreamSkill.Profile.Dump"), TEXT("Export recent frames and named hot spots."), FConsoleCommandDelegate::CreateStatic(&Dump));
	}
#endif
}
