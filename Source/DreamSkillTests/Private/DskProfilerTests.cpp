// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillProfiler.h"
#include "DreamSkillEffectProfile.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"

namespace UE::DreamSkill::Profiling::Tests
{
	static void SampleSubContact()
	{
		DSK_PROFILE_NAMED(Collision, TEXT("Sword"));
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskProfileNested, "DreamSkill.Performance.Recorder.Nested",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskProfileNested::RunTest(const FString&)
	{
		const auto Token = FRecorder::Begin();
		if (!TestTrue(TEXT("No other capture was interrupted"), Token != 0)) { return false; }
		ON_SCOPE_EXIT { FRecorder::End(Token); };
		TestTrue(TEXT("Owner-only lifecycle"), !FRecorder::Begin() && !FRecorder::End(Token + 1));
		{
			DSK_PROFILE_NAMED(Execution, TEXT("Cast"));
			{
				DSK_PROFILE_NAMED(Collision, TEXT("Sword"));
				SampleSubContact();
			}
			{ DSK_PROFILE_SCOPE(Animation); }
		}
		TestTrue(TEXT("Capture ends once"), FRecorder::End(Token) && !FRecorder::End(Token));
		TArray<Profiling::FFrame> Frames;
		TArray<FHotspot> Keys;
		uint64 Total = 0, Dropped = 0;
		FRecorder::Read(Frames, Keys, Total, Dropped);
		if (!TestTrue(TEXT("One recorded frame"), Frames.Num() == 1 && Total == 1 && Keys.Num() == 2)) { return false; }
		const auto& Frame = Frames[0];
		TestTrue(TEXT("Nested call counts"), Frame.Phases[int32(EPhase::Execution)].Calls == 1 &&
			Frame.Phases[int32(EPhase::Animation)].Calls == 1 && Frame.Phases[int32(EPhase::Collision)].Calls == 2);
		double Sum = 0;
		for (const auto& Item : Frame.Phases)
		{
			Sum += Item.SelfMs;
			TestTrue(TEXT("Mean and peak are consistent"), Item.PeakSelfMs <= Item.SelfMs && Item.SelfMs >= 0.);
		}
		TestTrue(TEXT("Repeated contacts retain the busiest frame and peak location"), Keys.ContainsByPredicate([&](const FHotspot& Hot)
		{
			return Hot.Key == TEXT("Sword") && Hot.MaxCallsPerFrame == 2 && Hot.PeakFrame == Frame.Number && Hot.BusiestFrame == Frame.Number;
		}));
		TestTrue(TEXT("Nested costs count once"), FMath::IsNearlyEqual(Sum, Frame.TotalSelfMs, 1.e-7) &&
			Frame.TotalSelfMs <= Frame.IntervalMs && !Dropped);
		const auto File = FPaths::ProjectSavedDir() / (TEXT("Profiler-") + FGuid::NewGuid().ToString() + TEXT(".json"));
		if (!TestTrue(TEXT("Export"), FRecorder::Export(File))) { return false; }
		ON_SCOPE_EXIT { IFileManager::Get().Delete(*File); };
		FString Body;
		TSharedPtr<FJsonObject> Root;
		TestTrue(TEXT("No overwrite"), !FRecorder::Export(File));
		TestTrue(TEXT("Versioned UTF-8 report"), FFileHelper::LoadFileToString(Body, *File) &&
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Body), Root) && Root.IsValid() &&
			Root->GetStringField(TEXT("schema")) == TEXT("DreamSkill.Profile.1") &&
			Root->GetArrayField(TEXT("sessionHotspots")).Num() == 2 && Root->GetArrayField(TEXT("frames")).Num() == 1);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskProfileGPU, "DreamSkill.Performance.Recorder.GpuOwnership",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskProfileGPU::RunTest(const FString&)
	{
		const uint64 First = FRecorder::Begin();
		if (!First) { return false; }
		FEffectProfile::Observe(First, TEXT("Old"));
		FRecorder::End(First);
		const uint64 Id = FRecorder::Begin();
		if (!Id) { return false; }
		FEffectProfile::Observe(Id, TEXT("CPU"));
		FEffectProfile::Observe(Id, TEXT("GPU"));
		FEffectProfile::Dispatch(First, TEXT("GPU"), 99999);
		FEffectProfile::Dispatch(Id, TEXT("Other"), 234);
		FEffectProfile::Dispatch(Id, TEXT("GPU"), 0);
		FEffectProfile::Dispatch(Id, TEXT("GPU"), 21);
		FEffectProfile::Dispatch(Id, TEXT("GPU"), 4);
		FRecorder::End(Id);
		FEffectProfile::Dispatch(Id, TEXT("GPU"), 99999);
		TArray<FEffectSample> Rows;
		uint64 Dropped = 0;
		FEffectProfile::Read(Rows, Dropped);
		TestTrue(TEXT("Only observed effects in the current session"), Rows.Num() == 2 && !Dropped &&
			Rows[0].System == TEXT("GPU") && Rows[0].Dispatches == 3 && Rows[0].TotalUs == 25 && Rows[0].PeakUs == 21 &&
			Rows[1].System == TEXT("CPU") && !Rows[1].Dispatches);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskProfileBounded, "DreamSkill.Performance.Recorder.Isolation",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskProfileBounded::RunTest(const FString&)
	{
		const uint64 First = FRecorder::Begin();
		if (!First) { return false; }
		uint64 Second = 0;
		{
			DSK_PROFILE_NAMED(Execution, TEXT("Retired"));
			FRecorder::End(First);
			Second = FRecorder::Begin();
			for (int32 I = 0; I < FRecorder::MaxHotspots + 3; ++I)
			{
				DSK_PROFILE_NAMED(Routing, FName(TEXT("DskFixtureKey"), I + 1));
			}
		}
		TestTrue(TEXT("Retired owner cannot stop fresh capture"), Second && !FRecorder::End(First) && FRecorder::End(Second));
		TArray<Profiling::FFrame> Frames;
		TArray<FHotspot> Keys;
		uint64 Total = 0, Dropped = 0;
		FRecorder::Read(Frames, Keys, Total, Dropped);
		TestTrue(TEXT("Bound named storage without losing totals"), Frames.Num() == 1 &&
			Frames[0].Phases[int32(EPhase::Execution)].Calls == 0 &&
			Frames[0].Phases[int32(EPhase::Routing)].Calls == FRecorder::MaxHotspots + 3 &&
			Keys.Num() == FRecorder::MaxHotspots && Dropped == 3);
		return !HasAnyErrors();
	}
}
#endif
