// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCompiler.h"
#include "DskTestExamples.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskPublish.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Tests::SpaceCompiler
{
	using namespace Compiler;

	static const FString ViewBlock = TEXT("        View {\n            Mode = World\n            Enter = 350ms\n")
		TEXT("            Return = 2750ms\n            Recover = 3400ms\n        }\n");
	static const FString RigBlock = TEXT("        CameraRig {\n            Anchor = Hero\n            Keys {\n")
		TEXT("                First {\n                    Time = 0ms\n                    Position = (0cm, 500cm, 100cm)\n                }\n")
		TEXT("                Last {\n                    Time = 3400ms\n                    Position = (0cm, 400cm, 100cm)\n                }\n")
		TEXT("            }\n        }\n");
	static const FString SpaceBlock = TEXT("        Space {\n            Mode = Isolated\n            Scene = Arena\n")
		TEXT("            Role = Hero\n            Enter = @Rise+1f\n            Return = @Back\n            Fallback = Short\n")
		TEXT("            Width = 1280\n            Height = 720\n            BudgetWidth = 640\n            BudgetHeight = 360\n        }\n");

	static FString Fixture()
	{
		return FString(TEXT("Skill Nova {\n    Entry = Cast\n    Action Cast {\n        Duration = 3600ms\n"))
			+ SpaceBlock + ViewBlock + RigBlock + TEXT("        FrameRate = 50\n        Roles { Hero = Self }\n")
			TEXT("        Markers {\n            Rise = 330ms\n            Back = 2750ms\n        }\n    }\n}");
	}

	static bool Compile(const FString& Body, FCompiledSet& Out, TArray<FIssue>& Issues, const FString& Stage = {})
	{
		return CompileDraft(FPaths::ProjectDir() / TEXT(".tmp/SpaceCompiler/Scenes.dsks"), [&](const FString& Path, FString& Text)
		{
			if (Path.EndsWith(TEXT("/Scenes.dsks"))) { Text = TEXT("SkillSet Scenes { Skills { Ultimate = Nova } }"); return true; }
			if (Path.EndsWith(TEXT("/Nova.dsk"))) { Text = Body; return true; }
			if (Path.EndsWith(TEXT("/Nova.dstage"))) { Text = Stage; return true; }
			return false;
		}, Out, Issues);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceContract, "DreamSkill.Compiler.Space.Contract",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSpaceContract::RunTest(const FString& Parameters)
	{
		FCompiledSet Set;
		TArray<FIssue> Issues;
		if (!Compile(Fixture(), Set, Issues))
		{
			AddError(Issues.Num() ? Issues[0].Diagnostic.Message : TEXT("Could not compile isolated rig."));
			return false;
		}
		const auto& Skill = Set.Slots.FindChecked(TEXT("Ultimate"));
		const auto& Action = Skill.Actions[0];
		const auto& Spec = Action.Space;
		TestTrue(TEXT("Native camera without optional scene or stage packages"), Action.CameraRig.bEnabled && Set.Stages.IsEmpty()
			&& Set.Dependencies.Num() == 2 && Spec.bEnabled && Spec.Mode == EDreamSkillSpaceMode::Isolated
			&& Spec.Fallback == EDreamSkillSpaceFallback::Short && Spec.Role == TEXT("Hero") && Spec.Scene == TEXT("Arena"));
		TestTrue(TEXT("Shared clock and dimensions"), Spec.EnterMs == 350 && Spec.ReturnMs == 2750
			&& Spec.Size == FIntPoint(1280, 720) && Spec.BudgetSize == FIntPoint(640, 360));
		auto Reject = [&](const TCHAR* Label, auto Change)
		{
			auto Snapshot = Skill;
			Change(Snapshot.Actions[0]);
			FString Error;
			TestTrue(Label, !Snapshot.Validate(Error) && Error.Contains(TEXT("Space")));
		};
		Reject(TEXT("Invalid mode"), [](auto& A) { A.Space.Mode = static_cast<EDreamSkillSpaceMode>(255); });
		Reject(TEXT("Invalid fallback"), [](auto& A) { A.Space.Fallback = static_cast<EDreamSkillSpaceFallback>(255); });
		Reject(TEXT("Package path instead of binding"), [](auto& A) { A.Space.Scene = TEXT("/Game/Maps/Arena.Arena"); });
		Reject(TEXT("No actor"), [](auto& A) { A.Space.Role = NAME_None; });
		Reject(TEXT("No camera"), [](auto& A) { A.CameraRig = {}; });
		Reject(TEXT("No viewer"), [](auto& A) { A.View.bEnabled = false; });
		Reject(TEXT("Budget exceeds full width"), [](auto& A) { A.Space.BudgetSize.X = A.Space.Size.X + 1; });
		Reject(TEXT("Reversed interval"), [](auto& A) { A.Space.ReturnMs = A.Space.EnterMs; });

		const FString OldSource = Fixture().Replace(*SpaceBlock, TEXT(""));
		if (!TestTrue(TEXT("Legacy view still compiles"), Compile(OldSource, Set, Issues))) { return false; }
		const auto& Old = Set.Slots.FindChecked(TEXT("Ultimate")).Actions[0];
		TestTrue(TEXT("No implicit scene request"), !Old.Space.bEnabled && Old.CameraRig.bEnabled && Old.View.bEnabled);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceDiagnostics, "DreamSkill.Compiler.Space.Diagnostics",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSpaceDiagnostics::RunTest(const FString& Parameters)
	{
		FCompiledSet Set;
		Set.SetId = TEXT("Previous");
		TArray<FIssue> Issues;
		auto Reject = [&](const FString& Before, const FString& After, const TCHAR* Site, const TCHAR* Code = TEXT("DSK4105"))
		{
			const FString Source = Fixture().Replace(*Before, *After, ESearchCase::CaseSensitive);
			const int32 Offset = Source.Find(Site, ESearchCase::CaseSensitive);
			int32 Line = 1, Column = 1;
			for (int32 I = 0; I < Offset; ++I)
			{
				if (Source[I] == '\n') { ++Line; Column = 1; }
				else { ++Column; }
			}
			const bool bBuilt = Compile(Source, Set, Issues);
			TestTrue(FString::Printf(TEXT("Reject %s at %d:%d"), Site, Line, Column), Offset != INDEX_NONE && !bBuilt
				&& Set.SetId == TEXT("Previous") && Issues.Num() == 1 && Issues[0].File.EndsWith(TEXT("/Nova.dsk"))
				&& Issues[0].Diagnostic.Code == Code && Issues[0].Diagnostic.Span.Line == Line && Issues[0].Diagnostic.Span.Column == Column);
		};
		Reject(ViewBlock, TEXT(""), TEXT("Space {"));
		Reject(RigBlock, TEXT(""), TEXT("Space {"));
		Reject(TEXT("Mode = Isolated"), TEXT("Mode = World"), TEXT("Mode = World"));
		Reject(TEXT("Scene = Arena"), TEXT(""), TEXT("Space {"));
		Reject(TEXT("Scene = Arena"), TEXT("Scene = \"/Game/Stage.Stage\""), TEXT("Scene = "));
		Reject(TEXT("Scene = Arena"), TEXT("Scene = World.Map"), TEXT("Scene = "));
		Reject(TEXT("Role = Hero"), TEXT("Role = None"), TEXT("Role = "));
		Reject(TEXT("Fallback = Short"), TEXT("Fallback = Hybrid"), TEXT("Fallback = "));
		Reject(TEXT("Enter = @Rise+1f"), TEXT("Enter = @Missing"), TEXT("Enter = "), TEXT("DSK3101"));
		Reject(TEXT("Enter = @Rise+1f"), TEXT("Enter = 2800ms"), TEXT("Enter = "));
		Reject(TEXT("Return = @Back"), TEXT("Return = 3400ms"), TEXT("Return = "));
		Reject(TEXT("Width = 1280"), TEXT("Width = 1.5"), TEXT("Width = "));
		Reject(TEXT("Height = 720"), TEXT("Height = 4097"), TEXT("Height = "));
		Reject(TEXT("Height = 720"), TEXT("Height = 0"), TEXT("Height = "));
		Reject(TEXT("BudgetWidth = 640"), TEXT("BudgetWidth = 1281"), TEXT("BudgetWidth = "));
		Reject(TEXT("BudgetHeight = 360"), TEXT("BudgetHeight = 721"), TEXT("BudgetHeight = "));
		Reject(TEXT("BudgetHeight = 360"), TEXT("BudgetHeight = 2cm"), TEXT("BudgetHeight = "));
		Reject(TEXT("BudgetHeight = 360"), TEXT("TransferPlayers = true"), TEXT("TransferPlayers = "));
#if DSK_WITH_STAGE
		const FString Late = Fixture().Replace(*RigBlock, TEXT("        Stage = \"Nova.dstage\"\n"));
		const FString Stage = TEXT("stage Nova\n  duration 3.6s\n  shots\n    A local (0, 200, 100) of Hero\n  camera\n")
			TEXT("    1s cut -> A hard\n    3s blend back 0.2s");
		TestTrue(TEXT("Camera must be ready at Enter"), !Compile(Late, Set, Issues, Stage) && Issues.Num() == 1
			&& Issues[0].File.EndsWith(TEXT("/Nova.dstage")) && Issues[0].Diagnostic.Code == TEXT("DSK4105"));
		const FString Delayed = Stage.Replace(TEXT("1s cut"), TEXT("0.1s cut"));
		TestTrue(TEXT("The host owns a shot before entry"), !Compile(Late, Set, Issues, Delayed) && Issues.Num() == 1
			&& Issues[0].Diagnostic.Code == TEXT("DSK4105") && Issues[0].Diagnostic.Span.Line == 6);
		TestTrue(TEXT("A cut at zero starts both directors"), Compile(Late, Set, Issues, Stage.Replace(TEXT("1s cut"), TEXT("0s cut"))));
#endif
		return !HasAnyErrors();
	}

#if DSK_WITH_STAGE
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceStarfall, "DreamSkill.Compiler.Space.Starfall",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSpaceStarfall::RunTest(const FString& Parameters)
	{
		FCompiledSet Set;
		TArray<FIssue> Issues;
		UDreamSkillSet* Asset = nullptr;
		const FString Source = UE::DreamSkill::Tests::ExampleRoot() / TEXT("Starfall/Starfall.dsks");
		const FString Folder = TEXT("/Game/SpaceTest_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		if (!CompileSet(Source, Set, Issues) || !PublishSet(Set, Folder, false, Asset, Issues) || !Asset)
		{
			for (const auto& Issue : Issues) { AddError(Issue.File + TEXT(" ") + Issue.Diagnostic.Message); }
			return false;
		}
		const auto* Skill = Asset->FindSkill(TEXT("Ultimate"));
		const auto* Action = Skill ? Skill->FindAction(TEXT("Cast")) : nullptr;
		if (!TestTrue(TEXT("Stage camera retained"), Action && Asset->Stages.Contains(TEXT("Ultimate.Cast")))) { return false; }
		const auto& Spec = Action->Space;
		TestTrue(TEXT("Hybrid handoff and two budgets"), Spec.bEnabled && Spec.Mode == EDreamSkillSpaceMode::Hybrid
			&& Spec.Fallback == EDreamSkillSpaceFallback::World && Spec.Scene == TEXT("StarOcean") && Spec.Role == TEXT("Hero")
			&& Spec.EnterMs == 350 && Spec.ReturnMs == 2750 && Spec.Size == FIntPoint(960, 540) && Spec.BudgetSize == FIntPoint(480, 270));
		TestTrue(TEXT("Authority cost, cooldown and hit remain on the same clock"), Skill->Cost.FindRef(TEXT("Energy")) == 100.f
			&& Skill->CooldownMs == 18000 && Action->HitEvents.Num() == 1 && Action->HitEvents[0].StartMs == 2800
			&& Action->HitEvents[0].Hit == TEXT("Pulse") && Action->View.RecoverMs == 3400 && Action->DurationMs == 3600);
		return !HasAnyErrors();
	}
#endif
}
#endif
