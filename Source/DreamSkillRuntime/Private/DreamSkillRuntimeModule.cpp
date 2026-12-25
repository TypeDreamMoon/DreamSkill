// Copyright DreamMoon. All Rights Reserved.

#include "Modules/ModuleManager.h"

#include "DreamSkillProfiler.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

class FDreamSkillRuntimeModule final : public IModuleInterface
{
	uint64 ReportOwner = 0;
	FString ReportPath;
	FDelegateHandle Shutdown;
#if WITH_DEV_AUTOMATION_TESTS
	FDelegateHandle TestExit;
#endif

	void FinishProfile()
	{
		using namespace UE::DreamSkill::Profiling;
		if (ReportOwner && FRecorder::End(ReportOwner))
		{
			if (FRecorder::Export(ReportPath))
			{
				UE_LOG(LogTemp, Display, TEXT("DSKPROFILE saved %s"), *ReportPath);
			}
			else { UE_LOG(LogTemp, Error, TEXT("DSKPROFILE expected a fresh JSON report path with a writable directory.")); }
		}
		ReportOwner = 0;
	}
public:
	virtual void StartupModule() override
	{
#if !UE_BUILD_SHIPPING
		if (FParse::Value(FCommandLine::Get(), TEXT("DreamSkillProfileReport="), ReportPath))
		{
			if (ReportPath.IsEmpty() || FPaths::IsRelative(ReportPath) || !ReportPath.EndsWith(TEXT(".json")) ||
				FPaths::FileExists(ReportPath) || !FPaths::DirectoryExists(FPaths::GetPath(ReportPath)))
			{
				UE_LOG(LogTemp, Error, TEXT("DSKPROFILE supply a new absolute JSON path."));
				return;
			}
			ReportOwner = UE::DreamSkill::Profiling::FRecorder::Begin();
			Shutdown = FCoreDelegates::OnEnginePreExit.AddRaw(this, &FDreamSkillRuntimeModule::FinishProfile);
#if WITH_DEV_AUTOMATION_TESTS
			// -TestExit can terminate the process without running OnEnginePreExit.
			FString ExitText;
			if (FParse::Value(FCommandLine::Get(), TEXT("TestExit="), ExitText) && ExitText == TEXT("Automation Test Queue Empty"))
			{
				TestExit = FAutomationTestFramework::Get().OnAfterAllTestsEvent.AddRaw(this, &FDreamSkillRuntimeModule::FinishProfile);
			}
#endif
		}
#endif
	}
	virtual void ShutdownModule() override
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (TestExit.IsValid()) { FAutomationTestFramework::Get().OnAfterAllTestsEvent.Remove(TestExit); }
#endif
		FCoreDelegates::OnEnginePreExit.Remove(Shutdown);
		FinishProfile();
		using namespace UE::DreamSkill::Profiling;
		FRecorder::End(FRecorder::Recording());
	}
};

IMPLEMENT_MODULE(FDreamSkillRuntimeModule, DreamSkillRuntime)
