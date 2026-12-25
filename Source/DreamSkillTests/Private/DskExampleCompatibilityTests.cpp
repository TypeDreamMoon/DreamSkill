// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCompiler.h"
#include "DskTestExamples.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE && DSK_WITH_TREE
namespace UE::DreamSkill::Tests::Compatibility
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FExamples, "DreamSkill.Compiler.Compatibility.ShippedExamples",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FExamples::RunTest(const FString&)
	{
		auto Verify = [&](const TCHAR* Name, int32 Actions, int32 Clips, int32 Routes, int32 Stages)
		{
			const FString Path = UE::DreamSkill::Tests::ExampleRoot() / Name / (FString(Name) + TEXT(".dsks"));
			Compiler::FCompiledSet Data;
			TArray<Compiler::FIssue> Issues;
			if (!Compiler::CompileSet(Path, Data, Issues))
			{
				AddError(FString(Name) + TEXT(" ") + (Issues.Num() ? Issues[0].Diagnostic.Message : TEXT("Could not compile.")));
				return;
			}
			TSet<FGuid> Seen;
			int32 ActionCount = 0, ClipCount = 0;
			for (const auto& Slot : Data.Slots)
			{
				for (const auto& Action : Slot.Value.Actions)
				{
					Seen.Add(Action.StableId);
					++ActionCount;
					for (const auto& Clip : Action.Clips) { Seen.Add(Clip.StableId); ++ClipCount; }
				}
			}
			for (const auto& Route : Data.Routes) { Seen.Add(Route.StableId); }
			TestTrue(Name, Data.Slots.Num() == 1 && ActionCount == Actions && ClipCount == Clips &&
				Data.Routes.Num() == Routes && Data.Stages.Num() == Stages &&
				!Seen.Contains(FGuid{}) && Seen.Num() == Actions + Clips + Routes);
		};
		Verify(TEXT("Training"), 2, 1, 4, 0);
		Verify(TEXT("Layered"), 1, 6, 2, 1);
		return !HasAnyErrors();
	}
}
#endif
