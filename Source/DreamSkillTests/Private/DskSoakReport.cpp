// Copyright DreamMoon. All Rights Reserved.

#include "DskSoakWorld.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && DSK_WITH_TREE

#include "DreamSkillComponent.h"
#include "DreamSkillRouter.h"
#include "DreamSkillResources.h"
#include "DreamSkillScheduler.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectIterator.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonWriter.h"

namespace UE::DreamSkill::Tests::Soak
{
	template<typename T>
	static int32 LiveObjects()
	{
		int32 Count = 0;
		for (TObjectIterator<T> It; It; ++It)
		{
			if (!It->IsTemplate()) { ++Count; }
		}
		return Count;
	}

	struct FCheckpoint
	{
		int32 Rounds, Worlds, Collected;
		int64 UsedPhysical, UsedVirtual;
		double WallSeconds;
		int32 Claimed, Hosts, Routers, Caches, Clocks;
		int64 NameTableBytes;
	};

	class FSoakCommand final : public IAutomationLatentCommand
	{
	public:
		FSoakCommand(FAutomationTestBase* InTest, int32 InRounds, FString Path, int32 InWorldSize)
			: Test(InTest), Requested(InRounds), Report(MoveTemp(Path)), WorldSize(InWorldSize)
		{
		}

		virtual bool Update() override
		{
			if (LastFrame == GFrameCounter) { return false; }
			LastFrame = GFrameCounter;
			++Updates;
			FString Error;
			if (Updates == 1)
			{
				Started = FPlatformTime::Seconds();
				if (!Run.Routes.Prepare(Error)) { return Finish(Error.IsEmpty() ? TEXT("Fixture initialization failed.") : Error); }
				if (!Checkpoint(Error)) { return Finish(Error); }
				return false;
			}

			// Full GC gets its own editor frame. Never keep a manually ticking world alive
			// across frames, and require both the pending and active teardown cases.
			if (bCollect)
			{
				if (!Checkpoint(Error)) { return Finish(Error); }
				bCollect = false;
				if (Run.Counts.Rounds == Requested)
				{
					const auto& Counts = Run.Counts;
					if (Run.Collected != Run.Worlds * 10 || Run.ResourceAcquires != Run.ResourceReleases ||
						Counts.Rounds != Run.NormalFinishes || Counts.Rounds != Run.Timeouts ||
						Counts.Deaths + Counts.Interruptions + Counts.Revisions != Counts.Rounds ||
						Counts.Branches != Counts.Revisions * 2 || Counts.Revisions != Counts.MismatchedTrees ||
						Counts.LateResults != Counts.Rounds + Counts.Deaths || Counts.StaleHandles != Counts.Revisions + Counts.Rounds ||
						Run.EndPlayAborts != Run.Worlds / 2 || Run.Samples < uint64(2 * Requested))
					{
						return Finish(TEXT("Unexpected final lifecycle or GC totals."));
					}
					return Finish({});
				}
				return false;
			}

			const double Start = FPlatformTime::Seconds();
			// Default runs bound each update by time. A fixed cohort keeps teardown
			// frequency independent of machine speed and concurrent work.
			const int32 StopAt = Run.Worlds == 0 ? Requested / 2 : Requested;
			const int32 Limit = FMath::Min(StopAt, Run.Counts.Rounds + (WorldSize ? WorldSize : 64));
			if (!Run.Batch(Limit, WorldSize ? MAX_dbl : 0.010, Error)) { return Finish(Error); }
			MaxWorldMs = FMath::Max(MaxWorldMs, 1000. * (FPlatformTime::Seconds() - Start));
			bCollect = Run.Worlds % 4 == 0 || Run.Counts.Rounds == Requested;
			return false;
		}

	private:
		bool Checkpoint(FString& Error)
		{
			const double Start = FPlatformTime::Seconds();
			const bool bCollected = Run.CheckCollection(Error);
			const double Now = FPlatformTime::Seconds();
			MaxGcMs = FMath::Max(MaxGcMs, (Now - Start) * 1000.);
			const auto Memory = FPlatformMemory::GetStats();
			const auto& Row = History.Add_GetRef(FCheckpoint{Run.Counts.Rounds, Run.Worlds, Run.Collected,
				int64(Memory.UsedPhysical), int64(Memory.UsedVirtual), Now - Started,
				GUObjectArray.GetObjectArrayNumMinusAvailable(), LiveObjects<UDreamSkillComponent>(),
				LiveObjects<UDreamSkillRouter>(), LiveObjects<UDreamSkillResources>(), LiveObjects<UDreamSkillScheduler>(),
				FName::GetNameTableMemorySize()});
			if (Run.Collections == 1 || Run.Collections % 8 == 0 || Row.Rounds == Requested || !bCollected)
			{
				UE_LOG(LogTemp, Display, TEXT("DSKSOAK progress=%d/%d worlds=%d GC=%d reclaimed=%d survivors=%d resident=%lld"),
					Row.Rounds, Requested, Row.Worlds, Run.Collections, Row.Collected, Run.Survivors, Row.UsedPhysical);
			}
			return bCollected;
		}

		bool Finish(const FString& Error)
		{
			if (!Error.IsEmpty()) { Test->AddError(Error); }
			FString Json;
			auto Writer = TJsonWriterFactory<>::Create(&Json);
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("schema"), TEXT("DreamSkill.Soak.1"));
			Writer->WriteValue(TEXT("passed"), Error.IsEmpty() && !Test->HasAnyErrors());
			Writer->WriteValue(TEXT("error"), Error);
			Writer->WriteValue(TEXT("scope"), TEXT("Local Game worlds, native StateTree, controllable asynchronous test backend. No map travel or network."));
			Writer->WriteValue(TEXT("requestedRounds"), Requested);
			Writer->WriteValue(TEXT("roundsPerWorld"), WorldSize);
			Writer->WriteValue(TEXT("rounds"), Run.Counts.Rounds);
			Writer->WriteValue(TEXT("editorUpdates"), Updates);
			Writer->WriteValue(TEXT("worlds"), Run.Worlds);
			Writer->WriteValue(TEXT("worldTicks"), Run.Ticks);
			Writer->WriteValue(TEXT("simulatedWorldSeconds"), Run.SimSeconds);
			Writer->WriteValue(TEXT("wallSeconds"), FPlatformTime::Seconds() - Started);
			Writer->WriteValue(TEXT("maxWorldBatchMs"), MaxWorldMs);
			Writer->WriteValue(TEXT("maxFullGcMs"), MaxGcMs);
			Writer->WriteValue(TEXT("equips"), Run.Counts.Equips);
			Writer->WriteValue(TEXT("branches"), Run.Counts.Branches);
			Writer->WriteValue(TEXT("deaths"), Run.Counts.Deaths);
			Writer->WriteValue(TEXT("staggerRecoveries"), Run.Counts.Interruptions);
			Writer->WriteValue(TEXT("timeouts"), Run.Timeouts);
			Writer->WriteValue(TEXT("lateResults"), Run.Counts.LateResults);
			Writer->WriteValue(TEXT("naturalCompletions"), Run.NormalFinishes);
			Writer->WriteValue(TEXT("activeAtTeardown"), Run.Worlds - Run.EndPlayAborts);
			Writer->WriteValue(TEXT("pendingAtTeardown"), Run.EndPlayAborts);
			Writer->WriteValue(TEXT("idleRevisionInstalls"), Run.Counts.Revisions);
			Writer->WriteValue(TEXT("mismatchedCompanionsRejected"), Run.Counts.MismatchedTrees);
			Writer->WriteValue(TEXT("staleHandlesRejected"), Run.Counts.StaleHandles);
			Writer->WriteValue(TEXT("firstReplayDifferenceRound"), Run.Routes.Divergence);
			Writer->WriteValue(TEXT("schedulerDispatches"), int64(Run.Dispatches));
			Writer->WriteValue(TEXT("schedulerVisits"), int64(Run.Visits));
			Writer->WriteValue(TEXT("schedulerSamples"), int64(Run.Samples));
			Writer->WriteValue(TEXT("writeRoleAcquires"), Run.RoleAcquires);
			Writer->WriteValue(TEXT("assetLeaseAcquires"), Run.ResourceAcquires);
			Writer->WriteValue(TEXT("assetLeaseReleases"), Run.ResourceReleases);
			Writer->WriteValue(TEXT("residualRoles"), Run.ResidualRoles);
			Writer->WriteValue(TEXT("residualHandles"), Run.ResidualHandles);
			Writer->WriteValue(TEXT("residualScheduled"), Run.ResidualScheduled);
			Writer->WriteValue(TEXT("residualResourceEntriesAndLeases"), Run.ResidualResources);
			Writer->WriteValue(TEXT("fullCollections"), Run.Collections);
			Writer->WriteValue(TEXT("reclaimedProbes"), Run.Collected);
			Writer->WriteValue(TEXT("survivingProbes"), Run.Survivors);
			Writer->WriteValue(TEXT("memoryScope"), TEXT("Process-wide bytes after full GC. Includes engine, editor, driver and harness memory."));
			if (History.Num() >= 2)
			{
				Writer->WriteValue(TEXT("physicalDeltaBytes"), History.Last().UsedPhysical - History[0].UsedPhysical);
				Writer->WriteValue(TEXT("virtualDeltaBytes"), History.Last().UsedVirtual - History[0].UsedVirtual);
			}
			Writer->WriteArrayStart(TEXT("checkpoints"));
			for (const auto& Row : History)
			{
				Writer->WriteObjectStart();
				Writer->WriteValue(TEXT("rounds"), Row.Rounds);
				Writer->WriteValue(TEXT("worlds"), Row.Worlds);
				Writer->WriteValue(TEXT("reclaimed"), Row.Collected);
				Writer->WriteValue(TEXT("usedPhysicalBytes"), Row.UsedPhysical);
				Writer->WriteValue(TEXT("usedVirtualBytes"), Row.UsedVirtual);
				Writer->WriteValue(TEXT("wallSeconds"), Row.WallSeconds);
				Writer->WriteValue(TEXT("estimatedObjectSlots"), Row.Claimed);
				Writer->WriteValue(TEXT("nameTableBytes"), Row.NameTableBytes);
				Writer->WriteValue(TEXT("liveHosts"), Row.Hosts);
				Writer->WriteValue(TEXT("liveRouters"), Row.Routers);
				Writer->WriteValue(TEXT("liveCaches"), Row.Caches);
				Writer->WriteValue(TEXT("liveSchedulers"), Row.Clocks);
				Writer->WriteObjectEnd();
			}
			Writer->WriteArrayEnd();
			Writer->WriteObjectEnd();
			Writer->Close();
			if (!FFileHelper::SaveStringToFile(Json, *Report, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
				&IFileManager::Get(), FILEWRITE_NoReplaceExisting))
			{
				Test->AddError(TEXT("Cannot create soak report: ") + Report);
			}
			UE_LOG(LogTemp, Display, TEXT("DSKSOAK %s rounds=%d worlds=%d survivors=%d report=%s"),
				Test->HasAnyErrors() ? TEXT("FAIL") : TEXT("PASS"), Run.Counts.Rounds, Run.Worlds, Run.Survivors, *Report);
			return true;
		}

		FAutomationTestBase* Test;
		int32 Requested;
		FString Report;
		int32 WorldSize;
		FWorldRun Run;
		TArray<FCheckpoint> History;
		int32 Updates = 0;
		uint64 LastFrame = MAX_uint64;
		double Started = 0., MaxWorldMs = 0., MaxGcMs = 0.;
		bool bCollect = false;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskDedicatedSoak, "DreamSkillSoak.Worlds",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskDedicatedSoak::RunTest(const FString&)
	{
		FString File, Count;
		if (!FParse::Value(FCommandLine::Get(), TEXT("DreamSkillSoakReport="), File))
		{
			AddInfo(TEXT("Opt in with -DreamSkillSoakReport=<new absolute .json> [-DreamSkillSoakRounds=4096] in a dedicated editor."));
			return true;
		}
		FPaths::NormalizeFilename(File);
		if (FPaths::IsRelative(File) || FPaths::GetExtension(File) != TEXT("json") ||
			!FPaths::DirectoryExists(FPaths::GetPath(File)) || FPaths::FileExists(File) || FPaths::DirectoryExists(File))
		{
			AddError(TEXT("Supply a new absolute .json path in an existing output directory."));
			return false;
		}
		int32 Rounds = 4096;
		if (FParse::Value(FCommandLine::Get(), TEXT("DreamSkillSoakRounds="), Count))
		{
			if (Count.Len() > 7 || !Count.IsNumeric() || Count.Contains(TEXT(".")) || !LexTryParseString(Rounds, *Count)
				|| Rounds < 6 || Rounds > 1000000)
			{
				AddError(TEXT("DreamSkillSoakRounds expects an integer between 6 and 1000000."));
				return false;
			}
		}
		int32 WorldSize = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("DreamSkillSoakWorldSize="), Count) &&
			(Count.Len() > 3 || !Count.IsNumeric() || Count.Contains(TEXT(".")) || !LexTryParseString(WorldSize, *Count)
				|| WorldSize < 1 || WorldSize > 512))
		{
			AddError(TEXT("DreamSkillSoakWorldSize expects an integer between 1 and 512."));
			return false;
		}
		ADD_LATENT_AUTOMATION_COMMAND(FSoakCommand(this, Rounds, File, WorldSize));
		return true;
	}
}

#endif
