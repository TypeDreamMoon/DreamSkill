// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCompiler.h"
#include "DskTestExamples.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskPublish.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include <limits>

namespace UE::DreamSkill::Tests::PairCompiler
{
	using namespace Compiler;

	static FString Examples()
	{
		return UE::DreamSkill::Tests::ExampleRoot() / TEXT("Paired");
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPairedExamples, "DreamSkill.Compiler.Paired.Examples",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FPairedExamples::RunTest(const FString& Parameters)
	{
		FCompiledSet Set;
		TArray<FIssue> Issues;
		UDreamSkillSet* Asset = nullptr;
		const FString Folder = TEXT("/Game/Paired_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		if (!CompileSet(Examples() / TEXT("Paired.dsks"), Set, Issues) || !PublishSet(Set, Folder, false, Asset, Issues) || !Asset)
		{
			for (const auto& Issue : Issues) { AddError(Issue.File + TEXT(" ") + Issue.Diagnostic.Message); }
			return false;
		}
		TestTrue(TEXT("Independent of animation, stage and tree assets"), Set.Backend == TEXT("Minimal")
			&& Set.Tree.IsNone() && Set.AnimSet.IsNone() && Set.Stages.IsEmpty() && Set.Slots.Num() == 3);
		struct FExpected
		{
			FName Slot, Skill, Effect, FromPose, ToPose, ToBone;
			int32 Align, Contact, Commit, Release, Duration;
			float Distance, Range, Travel;
			bool bInterrupt;
		};
		const FExpected Cases[] = {
			{ TEXT("Moon"), TEXT("MoonExecution"), TEXT("Execution"), TEXT("MoonStrike"), TEXT("MoonStagger"), TEXT("spine_03"),
				200, 450, 800, 1500, 1800, 85.f, 220.f, 0.f, false },
			{ TEXT("Chase"), TEXT("NonlethalChase"), TEXT("Capture"), TEXT("ChaseReach"), TEXT("ChasePull"), TEXT("spine_03"),
				160, 360, 640, 1050, 1250, 80.f, 280.f, 60.f, false },
			{ TEXT("Rescue"), TEXT("PartnerRescue"), TEXT("Rescue"), TEXT("RescueLift"), TEXT("RescueRise"), TEXT("hand_l"),
				250, 500, 900, 1400, 1650, 75.f, 200.f, 0.f, true }
		};
		for (const auto& Row : Cases)
		{
			const FString Prefix = Row.Slot.ToString() + TEXT(" ");
			const auto* Skill = Asset->FindSkill(Row.Slot);
			const auto* Action = Skill ? Skill->FindAction(Skill->Entry) : nullptr;
			if (!TestTrue(Prefix + TEXT("published entry"), Action && Skill->SkillId == Row.Skill && Skill->Entry == TEXT("PairUp")
				&& !Skill->bPassive && Action->Pair.bEnabled && Action->RoleDeclarations.Num() == 2)) { return false; }
			const auto& Spec = Action->Pair;
			TestTrue(Prefix + TEXT("one source of effects"), Spec.Effect == Row.Effect && Spec.bInterruptAfterCommit == Row.bInterrupt
				&& Action->Handlers.IsEmpty() && Action->HitEvents.IsEmpty() && Action->Motions.IsEmpty() && Action->Clips.IsEmpty());
			TestTrue(Prefix + TEXT("two pose bindings"), Spec.Initiator == TEXT("Hero") && Spec.Receiver == TEXT("Partner")
				&& Spec.InitiatorPose == Row.FromPose && Spec.ReceiverPose == Row.ToPose && Spec.FromBone == TEXT("hand_r") && Spec.ToBone == Row.ToBone);
			TestTrue(Prefix + TEXT("shared clock"), Action->DurationMs == Row.Duration && Action->Markers.FindRef(TEXT("Align")) == Row.Align
				&& Action->Markers.FindRef(TEXT("Contact")) == Row.Contact && Action->Markers.FindRef(TEXT("Commit")) == Row.Commit
				&& Action->Markers.FindRef(TEXT("Release")) == Row.Release);
			TestTrue(Prefix + TEXT("alignment and drag"), Spec.DistanceCm == Row.Distance && Spec.MaxDistanceCm == Row.Range
				&& Spec.MaxHeightCm == 60.f && Spec.TravelCm == Row.Travel);
		}

		// Also reject damaged snapshots when a caller bypasses the DSL.
		const auto& Original = Set.Slots.FindChecked(TEXT("Moon"));
		auto Reject = [&](const TCHAR* What, auto Edit)
		{
			FDreamSkillDefinition Copy = Original;
			Edit(Copy, Copy.Actions[0]);
			FString Error;
			TestTrue(What, !Copy.Validate(Error) && Error.Contains(TEXT("Interaction")));
		};
		Reject(TEXT("Non-finite separation"), [](auto&, auto& A) { A.Pair.DistanceCm = std::numeric_limits<float>::quiet_NaN(); });
		Reject(TEXT("Non-finite travel"), [](auto&, auto& A) { A.Pair.TravelCm = std::numeric_limits<float>::infinity(); });
		Reject(TEXT("Removed commit marker"), [](auto&, auto& A) { A.Markers.Remove(TEXT("Commit")); });
		Reject(TEXT("Missing participant"), [](auto&, auto& A) { A.RoleDeclarations.Remove(TEXT("Partner")); });
		Reject(TEXT("Conflicting symbol"), [](auto&, auto& A) { A.Roles.Add(TEXT("Hero"), TEXT("Target")); });
		Reject(TEXT("Passive snapshot"), [](auto& S, auto&) { S.bPassive = true; });
		Reject(TEXT("Instant snapshot"), [](auto&, auto& A) { A.bInstant = true; });
		Reject(TEXT("Parallel movement"), [](auto&, auto& A) { A.Motions.AddDefaulted(); });
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPairedDiagnostics, "DreamSkill.Compiler.Paired.Diagnostics",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FPairedDiagnostics::RunTest(const FString& Parameters)
	{
		FString Moon;
		if (!TestTrue(TEXT("Read original DSL"), FFileHelper::LoadFileToString(Moon, *(Examples() / TEXT("MoonExecution.dsk"))))) { return false; }
		FCompiledSet Set;
		Set.SetId = TEXT("Preserved");
		TArray<FIssue> Issues;
		auto Reject = [&](const TCHAR* Before, const TCHAR* After, const TCHAR* Site)
		{
			const FString Source = Moon.Replace(Before, After, ESearchCase::CaseSensitive);
			const int32 Offset = Source.Find(Site, ESearchCase::CaseSensitive);
			if (!TestTrue(TEXT("Edit exactly the fixture in memory"), Source != Moon && Offset != INDEX_NONE)) { return; }
			int32 Line = 1;
			int32 Column = 1;
			for (int32 I = 0; I < Offset; ++I)
			{
				if (Source[I] == '\n') { ++Line; Column = 1; }
				else { ++Column; }
			}
			const bool bBuilt = CompileDraft(Examples() / TEXT("Paired.dsks"), [&](const FString& Path, FString& Text)
			{
				if (Path.EndsWith(TEXT("/MoonExecution.dsk"))) { Text = Source; return true; }
				if (!Path.EndsWith(TEXT("/Paired.dsks"))) { return false; }
				Text = TEXT("SkillSet Paired {\n Backend = Minimal\n Skills { Moon = MoonExecution }\n}");
				return true;
			}, Set, Issues);
			const bool bLocated = !bBuilt && Set.SetId == TEXT("Preserved") && Issues.Num() == 1
				&& Issues[0].File.EndsWith(TEXT("MoonExecution.dsk")) && Issues[0].Diagnostic.Code == TEXT("DSK4102")
				&& Issues[0].Diagnostic.Span.Line == Line && Issues[0].Diagnostic.Span.Column == Column;
			if (!TestTrue(FString::Printf(TEXT("%s at %d:%d"), Site, Line, Column), bLocated) && Issues.Num())
			{
				AddError(FString::Printf(TEXT("%s at %d:%d"), *Issues[0].Diagnostic.Message, Issues[0].Diagnostic.Span.Line, Issues[0].Diagnostic.Span.Column));
			}
		};
		Reject(TEXT("Entry = PairUp"), TEXT("Type = Passive\n    Entry = PairUp"), TEXT("Type = Passive"));
		Reject(TEXT("Duration = 1800ms"), TEXT("Instant = true"), TEXT("Instant = true"));
		Reject(TEXT("Receiver = Partner"), TEXT("Receiver = Hero"), TEXT("Receiver = Hero"));
		Reject(TEXT("Receiver = Partner"), TEXT("Receiver = Missing"), TEXT("Receiver = Missing"));
		Reject(TEXT("Object(Self, Timing = Cast, Access = Write, Loss = Abort)"), TEXT("Self"), TEXT("Hero = Self"));
		Reject(TEXT("Object(Target"), TEXT("Component(Target"), TEXT("Partner = Component"));
		Reject(TEXT("Object(Self"), TEXT("Object(Target"), TEXT("Hero = Object"));
		Reject(TEXT("Target, Timing = Cast"), TEXT("Target, Timing = Hit"), TEXT("Partner = Object"));
		Reject(TEXT("Target, Timing = Cast"), TEXT("Target, Min = 0, Timing = Cast"), TEXT("Partner = Object"));
		Reject(TEXT("Target, Timing = Cast, Access = Write"), TEXT("Target, Access = Read"), TEXT("Partner = Object"));
		Reject(TEXT("Self, Timing = Cast, Access = Write, Loss = Abort"), TEXT("Self, Access = Write, Loss = Continue"), TEXT("Hero = Object"));
		Reject(TEXT("Contact = 450ms"), TEXT("Touch = 450ms"), TEXT("Markers {"));
		Reject(TEXT("Align = 200ms"), TEXT("Align = 0ms"), TEXT("Align = 0ms"));
		Reject(TEXT("Commit = 800ms"), TEXT("Commit = 450ms"), TEXT("Commit = 450ms"));
		Reject(TEXT("Release = 1500ms"), TEXT("Release = 1800ms"), TEXT("Release = 1800ms"));
		Reject(TEXT("Distance = 85cm"), TEXT("Distance = 0cm"), TEXT("Distance = 0cm"));
		Reject(TEXT("MaxDistance = 220cm"), TEXT("MaxDistance = 80cm"), TEXT("MaxDistance = 80cm"));
		Reject(TEXT("MaxHeight = 60cm"), TEXT("MaxHeight = 60ms"), TEXT("MaxHeight = 60ms"));
		Reject(TEXT("MaxHeight = 60cm"), TEXT("Travel = -1cm"), TEXT("Travel = -1cm"));
		Reject(TEXT("MaxHeight = 60cm"), TEXT("InterruptAfterCommit = yes"), TEXT("InterruptAfterCommit = yes"));
		Reject(TEXT("MaxHeight = 60cm"), TEXT("AssumeKill = true"), TEXT("AssumeKill = true"));
		Reject(TEXT("FromBone = hand_r"), TEXT("FromBone = None"), TEXT("FromBone = None"));
		Reject(TEXT("Effect = Execution"), TEXT(""), TEXT("Interaction {"));
		Reject(TEXT("Transitions {"), TEXT("Execute { Emit(TooSoon) }\n        Transitions {"), TEXT("Execute {"));
		auto Conflict = [&Reject](const TCHAR* Track, const TCHAR* Clip)
		{
			const FString Replacement = FString::Printf(TEXT("Timeline {\n            %s\n                %s\n        }\n        Transitions {"), Track, Clip);
			Reject(TEXT("Transitions {"), *Replacement, Clip);
		};
		Conflict(TEXT("motion"), TEXT("0ms..200ms rms Forward distance 50cm"));
		Conflict(TEXT("hit"), TEXT("450ms detect Duplicate"));
		Conflict(TEXT("blocking"), TEXT("0ms..200ms move Hero"));
		Conflict(TEXT("anim"), TEXT("0ms play AS_Other on Body master"));
		return !HasAnyErrors();
	}
}
#endif
