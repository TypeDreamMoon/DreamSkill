// Copyright DreamMoon. All Rights Reserved.

#include "DskScaleWorld.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "HAL/PlatformProperties.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonWriter.h"

namespace UE::DreamSkill::Tests::Scale
{
	using FWriter = TJsonWriter<>;

	// Nearest rank, without interpolation. Raw samples remain in dispatch order.
	static double Rank(const TArray<double>& Ordered, int32 Percent)
	{
		return Ordered[FMath::DivideAndRoundUp(Ordered.Num() * Percent, 100) - 1];
	}

	static void Distribution(FWriter& Writer, const TCHAR* Key, const TArray<double>& Data)
	{
		auto Ordered = Data;
		Ordered.Sort();
		Writer.WriteObjectStart(Key);
		Writer.WriteValue(TEXT("count"), Ordered.Num());
		Writer.WriteValue(TEXT("p50"), Rank(Ordered, 50));
		Writer.WriteValue(TEXT("p95"), Rank(Ordered, 95));
		Writer.WriteValue(TEXT("peak"), Ordered.Last());
		Writer.WriteArrayStart(TEXT("samples"));
		for (double Ms : Data) { Writer.WriteValue(Ms); }
		Writer.WriteArrayEnd();
		Writer.WriteObjectEnd();
	}

	static FString Report(const TArray<FRun>& Runs)
	{
		FString Text;
		auto Writer = TJsonWriterFactory<>::Create(&Text);
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("schema"), TEXT("DreamSkill.WorldHosts.1"));
		Writer->WriteValue(TEXT("engine"), FEngineVersion::Current().ToString());
		Writer->WriteValue(TEXT("platform"), FString(ANSI_TO_TCHAR(FPlatformProperties::PlatformName())));
		Writer->WriteValue(TEXT("tickHz"), FRun::TickRate);
		Writer->WriteValue(TEXT("framesPerCycle"), FRun::FramesPerCycle);
		Writer->WriteValue(TEXT("warmupCycles"), FRun::WarmupCycles);
		Writer->WriteValue(TEXT("population"), TEXT("Authority game world. Per unit: one actor and one independent sphere target. Direct project backend, no GAS, AI, skeletal animation or presentation."));
		Writer->WriteValue(TEXT("timing"), TEXT("Batch wall ms. Tick includes the whole fixture world. Active frame sums entry and tick without assertions. Contact ticks include the world, not just collision time. Nearest rank percentiles."));
		Writer->WriteValue(TEXT("memory"), TEXT("Fixed bytes sum the shallow sizes of seven UObjects per unit. Process deltas before setup to after warmup include unrelated activity and retained allocations."));
		Writer->WriteArrayStart(TEXT("runs"));
		for (const auto& Row : Runs)
		{
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("mode"), Row.bScheduled ? TEXT("scheduler") : TEXT("component"));
			Writer->WriteValue(TEXT("units"), Row.Units);
			Writer->WriteValue(TEXT("active"), Row.Active);
			Writer->WriteValue(TEXT("cycles"), Row.Cycles);
			Writer->WriteValue(TEXT("setupMs"), Row.SetupMs);
			Writer->WriteValue(TEXT("teardownMs"), Row.TeardownMs);
			Writer->WriteValue(TEXT("shallowObjectBytes"), Row.ObjectBytes);
			Writer->WriteValue(TEXT("processPhysicalDeltaBytes"), Row.PhysicalChange);
			Writer->WriteValue(TEXT("processVirtualDeltaBytes"), Row.VirtualChange);
			Writer->WriteObjectStart(TEXT("work"));
			Writer->WriteValue(TEXT("starts"), Row.Starts);
			Writer->WriteValue(TEXT("actionCommits"), Row.Entries);
			Writer->WriteValue(TEXT("actionEnds"), Row.Ends);
			Writer->WriteValue(TEXT("confirmedContacts"), Row.Contacts);
			Writer->WriteValue(TEXT("finished"), Row.Finished);
			Writer->WriteValue(TEXT("backendResets"), Row.Resets);
			Writer->WriteValue(TEXT("actorsRemoved"), Row.Removed);
			Writer->WriteValue(TEXT("idleSchedulerVisits"), Row.IdleVisits);
			Writer->WriteValue(TEXT("schedulerVisits"), Row.Visits);
			Writer->WriteValue(TEXT("schedulerClockSamples"), Row.Samples);
			Writer->WriteValue(TEXT("schedulerDriverSamples"), Row.DriverSamples);
			Writer->WriteValue(TEXT("schedulerDispatches"), Row.Dispatches);
			Writer->WriteObjectEnd();
			Writer->WriteObjectStart(TEXT("ms"));
			Distribution(*Writer, TEXT("idleTick"), Row.Idle);
			Distribution(*Writer, TEXT("startRequests"), Row.Requests);
			Distribution(*Writer, TEXT("actionHandoffs"), Row.Handoffs);
			Distribution(*Writer, TEXT("advanceTick"), Row.Advancing);
			Distribution(*Writer, TEXT("contactTick"), Row.ContactsTick);
			Distribution(*Writer, TEXT("completionTick"), Row.Completion);
			Distribution(*Writer, TEXT("activeFrame"), Row.ActiveFrame);
			Writer->WriteObjectEnd();
			Writer->WriteObjectEnd();
		}
		Writer->WriteArrayEnd();
		Writer->WriteObjectEnd();
		Writer->Close();
		return Text;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskScaleWorldSmoke, "DreamSkill.Performance.WorldSmoke",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskScaleWorldSmoke::RunTest(const FString&)
	{
		TArray<FRun> Runs;
		for (bool bScheduled : {true, false})
		{
			auto& Row = Runs.AddDefaulted_GetRef();
			if (!Measure(*this, 8, 3, 2, bScheduled, Row)) { return false; }
			TestTrue(TEXT("Only the three active units commit and hit twice per cycle"),
				Row.Starts == 6 && Row.Contacts == 12 && Row.Finished == 6 && Row.Ends == Row.Entries && Row.Removed == 16);
			TestTrue(TEXT("Idle and active samples cover the same frame count"),
				Row.Idle.Num() == 12 && Row.ActiveFrame.Num() == 12 && Row.ContactsTick.Num() == 4 && Row.Completion.Num() == 2);
		}
		TestTrue(TEXT("Both clock modes reported"), Report(Runs).Contains(TEXT("schedulerClockSamples")));
		const TArray<double> Ranks{ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20 };
		TestTrue(TEXT("Nearest-rank percentiles"), Rank(Ranks, 50) == 10 && Rank(Ranks, 95) == 19);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskScaleWorldHosts, "DreamSkillScale.WorldHosts",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskScaleWorldHosts::RunTest(const FString&)
	{
		FString File;
		if (!FParse::Value(FCommandLine::Get(), TEXT("DreamSkillScaleReport="), File))
		{
			AddInfo(TEXT("Run with -DreamSkillScaleReport=<new absolute .json path> in a dedicated editor for the full benchmark."));
			return true;
		}
		auto& FS = IFileManager::Get();
		if (FPaths::IsRelative(File) || !File.EndsWith(TEXT(".json")) || FS.FileExists(*File) ||
			FS.DirectoryExists(*File) || !FS.DirectoryExists(*FPaths::GetPath(File)))
		{
			AddError(TEXT("Supply a new absolute .json file inside an existing directory."));
			return false;
		}
		int32 Cycles = 24;
		FString Requested;
		if (FParse::Value(FCommandLine::Get(), TEXT("DreamSkillScaleCycles="), Requested) &&
			(!LexTryParseString(Cycles, *Requested) || Cycles < 1 || Cycles > 120))
		{
			AddError(TEXT("DreamSkillScaleCycles must be between 1 and 120."));
			return false;
		}

		TArray<FRun> Runs;
		// Paired processes can invert every population's order to expose warmup bias.
		bool bSchedulerFirst = !FParse::Param(FCommandLine::Get(), TEXT("DreamSkillScaleReverse"));
		for (const int32 Units : {1, 10, 50, 100, 200, 500})
		{
			for (int32 Active : {Units, Units == 500 ? 50 : 0})
			{
				if (!Active) { continue; }
				for (bool bScheduled : {bSchedulerFirst, !bSchedulerFirst})
				{
					auto& Row = Runs.AddDefaulted_GetRef();
					if (!Measure(*this, Units, Active, Cycles, bScheduled, Row)) { return false; }
					auto Ordered = Row.ActiveFrame;
					Ordered.Sort();
					AddInfo(FString::Printf(TEXT("DSKSCALE mode=%s units=%d active=%d cycles=%d contacts=%d p50=%.4f p95=%.4f peak=%.4f ms"),
						bScheduled ? TEXT("scheduler") : TEXT("component"), Units, Active, Cycles, Row.Contacts,
						Rank(Ordered, 50), Rank(Ordered, 95), Ordered.Last()));
				}
				bSchedulerFirst = !bSchedulerFirst;
			}
		}
		const auto Json = Report(Runs);
		if (!FFileHelper::SaveStringToFile(Json, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &FS, FILEWRITE_NoReplaceExisting))
		{
			AddError(TEXT("Cannot create the requested report. Existing files are never replaced."));
			return false;
		}
		AddInfo(TEXT("DSKSCALE saved ") + File);
		return !HasAnyErrors();
	}
}
#endif
