// Copyright DreamMoon. All Rights Reserved.

#include "SDskProfiler.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "SDskWorkspace.h"
#include "DreamSkillSandbox.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SWindow.h"

namespace UE::DreamSkill::Editor::Tests
{
	class FProfilerPanels final : public IAutomationLatentCommand
	{
	public:
		explicit FProfilerPanels(FAutomationTestBase* InTest) : Test(InTest) {}
		virtual bool Update() override
		{
			if (Last == GFrameCounter) { return false; }
			Last = GFrameCounter;
			if (!Workspace)
			{
				Workspace = SNew(SDskWorkspace);
				if (!Workspace->OpenCourt(false)) { return Finish(TEXT("Missing Court sample")); }
				Workspace->FocusPane(SDskWorkspace::EPane::Profiler);
				Panel = Workspace->Profiler;
				if (!Workspace->PaneManager->FindExistingLiveTab(FTabId("DreamSkill.Profiler"))) { return Finish(TEXT("Profiler dock missing")); }
				Window = SNew(SWindow).Title(INVTEXT("DreamSkill")).ClientSize(FVector2D(1650, 960))[Workspace.ToSharedRef()];
				FSlateApplication::Get().AddWindow(Window.ToSharedRef());
				Sandbox::FConfig Config;
				Config.Enemies = 3;
				Config.bAI = true;
				Config.EnemyHP = Config.HeroHP = 1000;
				if (!Game.Start(Config)) { return Finish(Game.State().Error); }
				return false;
			}
			if (FPlatformTime::Seconds() > Deadline) { return Finish(TEXT("Profiler sandbox timed out")); }
			if (!Game.State().Error.IsEmpty()) { return Finish(Game.State().Error); }
			if (!Game.State().bReady) { Game.Tick(0); return false; }
			if (!Step)
			{
				Game.Pause(false);
				Panel->Toggle();
				if (!Panel->Session) { return Finish(TEXT("Unexpected recorder owner")); }
			}
			if (Step < 180)
			{
				if (Step % 35 == 0)
				{
					Sandbox::FInput Input;
					Input.Command = Step % 70 == 0 ? Sandbox::ECommand::Strike : Sandbox::ECommand::Bolt;
					Game.Input(Input);
				}
				Game.Tick(.016);
			}
			if (Step == 180)
			{
				Panel->Stop();
				Panel->Refresh();
				Panel->SnapshotWorlds();
				Panel->Filter = TEXT("Execution");
				Panel->bSortByPeak = true;
				Panel->Refresh();
				Test->TestTrue(TEXT("Stage filter and peak priority"), Panel->Matches > 0 && Panel->Items.Num() > 0 &&
					Panel->Items[0].PeakSelfMs >= Panel->Items.Last().PeakSelfMs);
				Panel->Filter = TEXT("NotInAnyCapture");
				Panel->Refresh();
				Test->TestTrue(TEXT("Search only affects the list"), !Panel->Matches && Panel->Items.Num() > 0);
				Panel->Filter.Reset();
				Panel->bSortByPeak = false;
				Panel->Refresh();
				Test->TestTrue(TEXT("Real activity reached the inspector"), Panel->Samples.Num() >= 175 && Panel->Items.Num() &&
					Panel->Samples.ContainsByPredicate([](const auto& F) { return F.Phases[int32(Profiling::EPhase::Execution)].Calls != 0; }));
			}
			if (++Step < 188) { return false; }
			const FString Base = FPaths::ProjectSavedDir() / (TEXT("SkillProfile-") + FGuid::NewGuid().ToString());
			TArray<FColor> Pixels;
			FIntVector Size = FIntVector::ZeroValue;
			if (!FSlateApplication::Get().TakeScreenshot(Window.ToSharedRef(), Pixels, Size) || Pixels.IsEmpty())
			{
				return Finish(TEXT("Cannot capture profile inspector"));
			}
			for (auto& Pixel : Pixels) { Pixel.A = 255; }
			TArray64<uint8> Data;
			FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Data);
			Test->TestTrue(TEXT("PNG and recorded sample"), !Data.IsEmpty() && FFileHelper::SaveArrayToFile(Data, *(Base + TEXT(".png"))) &&
				Profiling::FRecorder::Export(Base + TEXT(".json")));
			Test->AddInfo(TEXT("DSKPROFILE UI ") + Base);
			Panel->Toggle();
			if (const auto Tab = Workspace->PaneManager->FindExistingLiveTab(FTabId("DreamSkill.Profiler"))) { Tab->RequestCloseTab(); }
			Test->TestTrue(TEXT("Closing the profiler releases its capture"), !Profiling::FRecorder::Recording());
			return Finish();
		}
	private:
		FAutomationTestBase* Test;
		Sandbox::FSession Game;
		TSharedPtr<SDskWorkspace> Workspace;
		TSharedPtr<SDskProfiler> Panel;
		TSharedPtr<SWindow> Window;
		uint64 Last = MAX_uint64;
		int32 Step = 0;
		const double Deadline = FPlatformTime::Seconds() + 150.;
		bool Finish(const FString& Message = {})
		{
			if (!Message.IsEmpty()) { Test->AddError(Message); }
			if (Panel) { Panel->Stop(); }
			Game.Stop();
			if (Workspace) { Workspace->ClosePanes(); }
			if (Window) { Window->RequestDestroyWindow(); }
			return true;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskProfilePanelCapture, "DreamSkillCapture.Profiler",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	bool FDskProfilePanelCapture::RunTest(const FString&)
	{
		if (!FParse::Param(FCommandLine::Get(), TEXT("DreamSkillCapture")))
		{
			AddWarning(TEXT("Run with -DreamSkillCapture in an isolated rendering editor.")); return true;
		}
		ADD_LATENT_AUTOMATION_COMMAND(FProfilerPanels(this));
		return true;
	}
}
#endif
