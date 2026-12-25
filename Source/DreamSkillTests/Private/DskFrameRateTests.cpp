// Copyright DreamMoon. All Rights Reserved.

#include "DskFrameRateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && DSK_WITH_TREE

#include "DreamSkillCompiler.h"
#include "DskPublish.h"
#include "DskWorldBudget.h"
#include "DskTreeCompiler.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonWriter.h"
#include "StateTree.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Tests::Rate
{
	struct FLoadout
	{
		int32 Full = 0;
		TStrongObjectPtr<UDreamSkillSet> Set;
		TStrongObjectPtr<UStateTree> Tree;
		FString Fingerprint;

		bool Build(FAutomationTestBase& Test, bool bCold, const FString& Folder)
		{
			Full = bCold ? 900 : 600;
			Compiler::FCompiledSet Compiled;
			TArray<Compiler::FIssue> Issues;
			auto Report = [&]
			{
				for (const auto& I : Issues) { Test.AddError(I.File + TEXT(" ") + I.Diagnostic.Code + TEXT(" ") + I.Diagnostic.Message); }
				return false;
			};
			if (Folder.IsEmpty())
			{
				// Self-contained clock protocol for hosts without project content.
				const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp/RateFixture"));
				TMap<FString, FString> Text;
				Text.Add(TEXT("Temperature.dsks"), TEXT(R"(SkillSet Temperature
{
    Backend = RateTest
    InputBuffer = 140ms
    Tree = "Actions.dtr"
    Inputs {
        IA_Fire = Input.Fire
        IA_Blade = Input.Blade
    }
    Skills {
        Gun = Charged
        Edge = Blade
    }
})"));
				Text.Add(TEXT("Charged.dsk"), FString::Printf(TEXT(R"(Skill Charged
{
    Entry = Aim
    Ability = GA_DreamSkill
    Action Aim {
        Duration = 30s
        Markers { Full = %dms }
        Timeline {
            combo
                0ms..@Full window Tap
                @Full..100%% window Charged
        }
        Transitions {
            Light -> Shot on Input.Fire.Released within Tap
            Heavy -> Slug on Input.Fire.Released within Charged
            Finish -> End on Completed
        }
    }
    Action Shot {
        Duration = 180ms
        Transitions { Finish -> End on Completed }
    }
    Action Slug {
        Duration = 500ms
        Transitions { Finish -> End on Completed }
    }
})"), Full));
				Text.Add(TEXT("Blade.dsk"), FString::Printf(TEXT(R"(Skill Blade
{
    Entry = Cut1
    Ability = GA_DreamSkill
    Action Cut1 {
        Duration = 640ms
        Timeline {
            combo
                %dms..330ms window Chain
        }
        Transitions {
            Link -> Cut2 on Input.Blade within Chain
            Finish -> End on Completed
        }
    }
    Action Cut2 {
        Duration = 450ms
        Transitions { Finish -> End on Completed }
    }
})"), bCold ? 210 : 140));
				Text.Add(TEXT("Actions.dtr"), TEXT(R"(StateTree(Name="Skill/ST_Temperature", Schema=SkillComponent)
{
    SkillRoutes {
        First from Idle -> Edge.Cut1 on Input.Blade
        Draw from Idle -> Gun.Aim on Input.Fire
    }
})"));
				if (!Compiler::CompileDraft(Root / TEXT("Temperature.dsks"), [&](const FString& Path, FString& Out)
					{
						const FString* Value = Text.Find(FPaths::GetCleanFilename(Path));
						if (Value) { Out = *Value; }
						return Value != nullptr;
					}, Compiled, Issues)) { return Report(); }
			}
			else if (!Compiler::CompileSet(Folder / (bCold ? TEXT("RinCold.dsks") : TEXT("RinFrost.dsks")), Compiled, Issues))
			{
				return Report();
			}
			Fingerprint = Compiled.Fingerprint;
			UDreamSkillSet* Preview = nullptr;
			if (!Compiler::PublishSet(Compiled, TEXT("/Game/DreamSkillRate"), false, Preview, Issues)) { return Report(); }
			Set.Reset(Preview);
			// Only replace the cost adapter on this transient copy. Use the real compiled actions and native tree.
			Set->Backend = TEXT("AsyncTest");
			UStateTree* Graph = nullptr;
			if (!Compiler::BuildSkillTree(*Set, {}, false, Graph, Issues)) { return Report(); }
			Tree.Reset(Graph);
			return Test.TestTrue(TEXT("The rate graph is executable"), Tree.IsValid() && Tree->IsReadyToRun());
		}
	};

	static TArray<int32> Cadence(int32 Fps)
	{
		TArray<int32> Times;
		static constexpr int32 Jitter[] = { 7, 33, 11, 45, 16, 8, 26, 14 };
		int32 Clock = 0;
		for (int32 Frame = 1; Clock < 1100; ++Frame)
		{
			if (Fps > 0) { Clock = FMath::RoundToInt(Frame * 1000. / Fps); }
			else if (Fps == 0) { Clock += Jitter[(Frame - 1) % UE_ARRAY_COUNT(Jitter)]; }
			else { Clock += Frame == 2 || Frame == 21 ? 253 : 17; }
			Times.Add(Clock);
		}
		return Times;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskRateMatrix, "DreamSkill.FrameRate.Matrix",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// A synchronous loop creates thirty worlds before the renderer can retire the
	// first one. Keep each game world local to a single update, preserve the same
	// test inputs, and allow the render thread to finish a frame between cadences.
	class FRateMatrixCommand final : public IAutomationLatentCommand
	{
	public:
		explicit FRateMatrixCommand(FAutomationTestBase& InTest) : Test(InTest) {}

		bool Update() override
		{
			if (LastFrame == GFrameCounter) { return false; }
			LastFrame = GFrameCounter;
			if (!Index && !Prepare()) { Test.AddError(TEXT("Cannot build the rate fixtures.")); return true; }
			static constexpr int32 Cadences[] = {15, 24, 30, 45, 60, 90, 120, 144, 0, -1};
			const int32 Fps = Cadences[Index++];
			const TArray<int32> Times = Cadence(Fps);
			FResult Row;
			if (Fps > 0) { Row.Name = FString::Printf(TEXT("%dfps"), Fps); }
			else { Row.Name = Fps == 0 ? TEXT("jitter") : TEXT("hitch253ms"); }
			if (!RunCombat(Test, Times, Row)) { Test.AddError(Row.Name + TEXT(" combat failed")); return true; }
			if (!FirstSweep) { FirstSweep = Row.SweepMs; }
			Test.TestTrue(Row.Name + TEXT(" blade hit time stable"), FMath::IsNearlyEqual(Row.SweepMs, FirstSweep, 1.e-3));
			if (!RunRoutes(Test, *Warm.Set, *Warm.Tree, Warm.Full, Times, Row)) { Test.AddError(Row.Name + TEXT(" warm route failed")); return true; }
			const int32 WarmCombo = Row.ComboMs;
			if (!RunRoutes(Test, *Cold.Set, *Cold.Tree, Cold.Full, Times, Row)) { Test.AddError(Row.Name + TEXT(" cold route failed")); return true; }
			Test.TestEqual(Row.Name + TEXT(" route branches"), Row.Branches, 12);
			CheckTestWorldBudget();
			Test.AddInfo(FString::Printf(TEXT("DSKRATE %s steps=%d maxStep=%d branches=%d markers=%d sweeps=%d+%d hits=%d paid=%d fireFrame=%d contactFrame=%d"),
				*Row.Name, Row.Ticks, Row.MaxStepMs, Row.Branches, Row.Markers, Row.Samples, Row.Closing,
				Row.Hits, Row.Paid, Row.FireMs, Row.ContactMs));
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("cadence"), Row.Name);
			Writer->WriteValue(TEXT("combatFrames"), Row.Ticks);
			Writer->WriteValue(TEXT("maxStepMs"), Row.MaxStepMs);
			Writer->WriteValue(TEXT("routes"), Row.Branches);
			Writer->WriteValue(TEXT("warmChainObservedMs"), WarmCombo);
			Writer->WriteValue(TEXT("coldChainObservedMs"), Row.ComboMs);
			Writer->WriteValue(TEXT("markers"), Row.Markers);
			Writer->WriteValue(TEXT("bladeSamples"), Row.Samples);
			Writer->WriteValue(TEXT("closingSweeps"), Row.Closing);
			Writer->WriteValue(TEXT("bladeContactMs"), Row.SweepMs);
			Writer->WriteValue(TEXT("debits"), Row.Paid);
			Writer->WriteValue(TEXT("effects"), Row.Hits);
			Writer->WriteValue(TEXT("launchFrameMs"), Row.FireMs);
			Writer->WriteValue(TEXT("impactFrameMs"), Row.ContactMs);
			Writer->WriteValue(TEXT("flightErrorCm"), Row.FlightErrorCm);
			Writer->WriteValue(TEXT("retired"), Row.Cleanup);
			Writer->WriteObjectEnd();
			if (Index < int32(UE_ARRAY_COUNT(Cadences))) { return false; }
			Writer->WriteArrayEnd();
			Writer->WriteObjectEnd();
			Writer->Close();
			if (!Report.IsEmpty() && !Test.HasAnyErrors())
			{
				Test.TestTrue(TEXT("Save rate evidence to a new absolute .json file"), !FPaths::IsRelative(Report) &&
					Report.EndsWith(TEXT(".json")) && !FPaths::FileExists(Report) && FPaths::DirectoryExists(FPaths::GetPath(Report)) &&
					FFileHelper::SaveStringToFile(Text, *Report,
						FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_NoReplaceExisting));
			}
			return true;
		}

	private:
		bool Prepare()
		{
			FString Folder;
			FParse::Value(FCommandLine::Get(), TEXT("DreamSkillRateRin="), Folder);
			FParse::Value(FCommandLine::Get(), TEXT("DreamSkillRateReport="), Report);
			if (!Warm.Build(Test, false, Folder) || !Cold.Build(Test, true, Folder)) { return false; }
			Writer = TJsonWriterFactory<>::Create(&Text);
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("schema"), TEXT("DreamSkill.FrameRate.1"));
			Writer->WriteValue(TEXT("projectSources"), !Folder.IsEmpty());
			Writer->WriteValue(TEXT("warm"), Warm.Fingerprint);
			Writer->WriteValue(TEXT("cold"), Cold.Fingerprint);
			Writer->WriteArrayStart(TEXT("samples"));
			return true;
		}

		FAutomationTestBase& Test;
		FLoadout Warm, Cold;
		FString Text, Report;
		TSharedPtr<TJsonWriter<>> Writer;
		uint64 LastFrame = MAX_uint64;
		int32 Index = 0;
		double FirstSweep = 0.;
	};

	bool FDskRateMatrix::RunTest(const FString&)
	{
		ADD_LATENT_AUTOMATION_COMMAND(FRateMatrixCommand(*this));
		return true;
	}
}
#endif
