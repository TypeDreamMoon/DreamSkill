// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCompiler.h"
#include "DskTestExamples.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskPublish.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include <limits>
#if DSK_WITH_STAGE
#include "DreamStageData.h"
#endif

namespace UE::DreamSkill::Tests::ViewCompiler
{
	using namespace Compiler;

	static const FString Orbit = TEXT("Skill Orbit {\n    Entry = Cast\n    Action Cast {\n        Duration = 2s\n")
		TEXT("        View {\n            Mode = World\n            Enter = @Rise+1f\n            Return = 75%\n")
		TEXT("            Recover = @End-50ms\n            Fade = 5f\n            HideHUD = false\n        }\n")
		TEXT("        Markers { Rise = 350ms }\n        FrameRate = 50\n    }\n}");

	static bool Build(const FString& Skill, FCompiledSet& Set, TArray<FIssue>& Issues, const FString& Stage = {})
	{
		return CompileDraft(FPaths::ProjectDir() / TEXT(".tmp/DreamSkillView/Scene.dsks"), [&](const FString& Path, FString& Text)
		{
			if (Path.EndsWith(TEXT("/Scene.dsks"))) { Text = TEXT("SkillSet Scene { Skills { Ultimate = Orbit } }"); return true; }
			if (Path.EndsWith(TEXT("/Orbit.dsk"))) { Text = Skill; return true; }
			if (Path.EndsWith(TEXT("/Orbit.dstage"))) { Text = Stage; return true; }
			return false;
		}, Set, Issues);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FViewClock, "DreamSkill.Compiler.View.Clock",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FViewClock::RunTest(const FString& Parameters)
	{
		FCompiledSet Set;
		TArray<FIssue> Issues;
		if (!Build(Orbit, Set, Issues))
		{
			AddError(Issues.Num() ? Issues[0].Diagnostic.Message : TEXT("Cannot compile World view."));
			return false;
		}
		auto& Skill = Set.Slots.FindChecked(TEXT("Ultimate"));
		auto& Action = Skill.Actions[0];
		const auto& View = Action.View;
		TestTrue(TEXT("Forward markers, percent, frames and End share the action clock"), View.bEnabled && View.Mode == EDreamSkillViewMode::World
			&& View.EnterMs == 370 && View.ReturnMs == 1500 && View.RecoverMs == 1950 && View.FadeMs == 100);
		TestTrue(TEXT("No implicit viewer restrictions"), !View.bHideHUD && !View.bBlockMove && !View.bBlockLook && View.Exposure == 0.f);
		FString Error;
		Action.View.Exposure = std::numeric_limits<float>::quiet_NaN();
		TestTrue(TEXT("Reject malformed asset exposure"), !Skill.Validate(Error) && Error.Contains(TEXT("View.Exposure")));
		Action.View.Exposure = 0.f;
		Action.View.Mode = static_cast<EDreamSkillViewMode>(255);
		TestTrue(TEXT("Reject unknown asset mode"), !Skill.Validate(Error) && Error.Contains(TEXT("View.Mode")));
		Action.View.Mode = EDreamSkillViewMode::World;
		auto& Clip = Action.Clips.AddDefaulted_GetRef();
		Clip.Track = TEXT("light");
		Clip.bPresentation = true;
		TestTrue(TEXT("Reject global tracks on an existing asset"), !Skill.Validate(Error) && Error.Contains(TEXT("View")));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FViewDiagnostics, "DreamSkill.Compiler.View.Diagnostics",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FViewDiagnostics::RunTest(const FString& Parameters)
	{
		FCompiledSet Set;
		Set.SetId = TEXT("Preserved");
		TArray<FIssue> Issues;
		auto Reject = [&](const TCHAR* Before, const TCHAR* After, int32 Line, const TCHAR* Code = TEXT("DSK4103"))
		{
			const FString Source = Orbit.Replace(Before, After, ESearchCase::CaseSensitive);
			const bool bOk = Build(Source, Set, Issues);
			TestTrue(FString::Printf(TEXT("Reject %s at line %d"), After, Line), !bOk && Set.SetId == TEXT("Preserved")
				&& Issues.Num() == 1 && Issues[0].File.EndsWith(TEXT("/Orbit.dsk")) && Issues[0].Diagnostic.Code == Code
				&& Issues[0].Diagnostic.Span.Line == Line && Issues[0].Diagnostic.Span.Column > 0);
		};
		Reject(TEXT("Mode = World"), TEXT("Mode = Hybrid"), 6);
		Reject(TEXT("Mode = World"), TEXT(""), 5);
		Reject(TEXT("Enter = @Rise+1f"), TEXT("Enter = @Absent"), 7, TEXT("DSK3101"));
		Reject(TEXT("Return = 75%"), TEXT("Return = 370ms"), 8);
		Reject(TEXT("Recover = @End-50ms"), TEXT("Recover = 1200ms"), 9);
		Reject(TEXT("Recover = @End-50ms"), TEXT("Recover = 2001ms"), 9, TEXT("DSK3101"));
		Reject(TEXT("Fade = 5f"), TEXT("Fade = 600ms"), 10);
		Reject(TEXT("Fade = 5f"), TEXT("Fade = -1ms"), 10);
		Reject(TEXT("Fade = 5f"), TEXT("Fade = 5cm"), 10);
		Reject(TEXT("HideHUD = false"), TEXT("BlockLook = 1"), 11);
		Reject(TEXT("HideHUD = false"), TEXT("Exposure = -9"), 11);
		Reject(TEXT("HideHUD = false"), TEXT("Exposure = 2ms"), 11);
		Reject(TEXT("HideHUD = false"), TEXT("WorldTime = 0.2"), 11);
		Reject(TEXT("Duration = 2s"), TEXT("Instant = true"), 5);
		Reject(TEXT("FrameRate = 50"), TEXT("Interaction { }"), 5);
		Reject(TEXT("FrameRate = 50"), TEXT("View { Mode = World }"), 14, TEXT("DSK2004"));
		for (const TCHAR* Track : { TEXT("light\n                0s restore 1s"), TEXT("audio\n                0s sound S_Full"),
			TEXT("ui\n                0s hide hud"), TEXT("camera\n                0s shake CS_Test") })
		{
			const FString Added = FString(TEXT("Timeline {\n            ")) + Track + TEXT("\n        }");
			Reject(TEXT("FrameRate = 50"), *Added, 16);
		}
#if DSK_WITH_STAGE
		const FString WithStage = Orbit.Replace(TEXT("FrameRate = 50"), TEXT("Stage = \"Orbit.dstage\""));
		auto RejectStage = [&](const FString& Text, int32 Line)
		{
			const bool bOk = Build(WithStage, Set, Issues, Text);
			TestTrue(FString::Printf(TEXT("External stage error at line %d"), Line), !bOk && Set.SetId == TEXT("Preserved")
				&& Issues.Num() == 1 && Issues[0].File.EndsWith(TEXT("/Orbit.dstage")) && Issues[0].Diagnostic.Code == TEXT("DSK4103")
				&& Issues[0].Diagnostic.Span.Line == Line);
		};
		RejectStage(TEXT("stage Orbit\n  duration 2s\n  light\n    0s ramp dark 0.2s\n    1s restore 0.2s"), 4);
		RejectStage(TEXT("stage Orbit\n  duration 2s\n  shots\n    A local (0, 200, 100)\n  camera\n    0s cut -> A hard\n    1.9s blend back 0.1s"), 7);
#endif
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStarfallCompiler, "DreamSkill.Compiler.View.Starfall",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FStarfallCompiler::RunTest(const FString& Parameters)
	{
		const FString Path = UE::DreamSkill::Tests::ExampleRoot() / TEXT("Starfall/Starfall.dsks");
		FCompiledSet Set;
		TArray<FIssue> Issues;
#if DSK_WITH_STAGE
		UDreamSkillSet* Asset = nullptr;
		const FString Folder = TEXT("/Game/Starfall_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		if (!CompileSet(Path, Set, Issues) || !PublishSet(Set, Folder, false, Asset, Issues) || !Asset)
		{
			for (const auto& Issue : Issues) { AddError(Issue.File + TEXT(" ") + Issue.Diagnostic.Message); }
			return false;
		}
		const auto* Skill = Asset->FindSkill(TEXT("Ultimate"));
		const auto* Action = Skill ? Skill->FindAction(TEXT("Cast")) : nullptr;
		if (!TestTrue(TEXT("Publish Ultimate.Cast"), Action && Skill->Entry == TEXT("Cast") && Skill->SkillId == TEXT("StarfallCast")
			&& Set.Tree.IsNone() && Set.Backend == TEXT("GAS") && Skill->Ability == TEXT("GA_DreamSkill"))) { return false; }
		TestTrue(TEXT("One skill-level cost"), Skill->Cost.Num() == 1 && Skill->Cost.FindRef(TEXT("Energy")) == 100.f
			&& Action->Cost.IsEmpty() && Skill->CooldownMs == 18000);
		const auto& M = Action->Markers;
		TestTrue(TEXT("Six shared markers"), Action->DurationMs == 3600 && M.Num() == 6 && M.FindRef(TEXT("EnterStage")) == 350
			&& M.FindRef(TEXT("Charge")) == 1200 && M.FindRef(TEXT("Release")) == 2600 && M.FindRef(TEXT("Return")) == 2750
			&& M.FindRef(TEXT("Impact")) == 2800 && M.FindRef(TEXT("Recover")) == 3400);
		const auto& V = Action->View;
		TestTrue(TEXT("Override viewer settings"), V.bEnabled && V.Mode == EDreamSkillViewMode::Override && V.EnterMs == 350
			&& V.ReturnMs == 2750 && V.RecoverMs == 3400 && V.FadeMs == 100 && V.Exposure == -1.5f && V.bHideHUD && V.bBlockMove && V.bBlockLook);
		const auto* Hit = Skill->FindHit(TEXT("Pulse"));
		TestTrue(TEXT("One authority point query"), Hit && Hit->Shape == EDreamSkillHitShape::Sphere && Hit->Origin == TEXT("Self")
			&& Hit->RadiusCm == 1200.f && Hit->Filter == TEXT("Enemy") && Hit->Effect == TEXT("GE_StarfallDamage")
			&& Hit->Power == TEXT("40") && !Hit->RepeatIntervalMs && Action->Roles.Num() == 1 && Action->Roles.FindRef(TEXT("Hero")) == TEXT("Self")
			&& Action->Handlers.IsEmpty() && Action->HitEvents.Num() == 1 && Action->HitEvents[0].Hit == TEXT("Pulse")
			&& Action->HitEvents[0].StartMs == 2800 && Action->HitEvents[0].EndMs == INDEX_NONE);
		const auto Stage = Set.Stages.FindRef(TEXT("Ultimate.Cast"));
		if (!TestTrue(TEXT("Camera compiled and published"), Stage.IsValid() && Asset->Stages.Contains(TEXT("Ultimate.Cast"))
			&& !Stage->Entries.IsEmpty() && Stage->Restore.IsEmpty())) { return false; }
		for (const auto& Entry : Stage->Entries) { TestTrue(TEXT("Camera only"), Entry.Track == EDnaStageTrack::Camera); }
		const auto& Back = Stage->Entries.Last();
		TestTrue(TEXT("Blend back ends at recovery"), Back.Verb == EDnaStageVerb::BlendBack
			&& FMath::IsNearlyEqual(1000.f * (Back.Start + Back.Over), float(V.RecoverMs), 0.5f));
#else
		TestTrue(TEXT("Stage dependency remains explicit"), !CompileSet(Path, Set, Issues) && Issues.Num() == 1
			&& Issues[0].Diagnostic.Code == TEXT("DSK3203"));
#endif
		return !HasAnyErrors();
	}
}
#endif
