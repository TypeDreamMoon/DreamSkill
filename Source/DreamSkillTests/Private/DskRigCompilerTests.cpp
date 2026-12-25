// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCompiler.h"
#include "DskTestExamples.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskPublish.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include <limits>

namespace UE::DreamSkill::Tests::RigCompiler
{
	using namespace Compiler;
	using EEase = EDreamSkillCameraEase;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigExamples, "DreamSkill.Compiler.CameraRig.Examples",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FRigExamples::RunTest(const FString& Parameters)
	{
		const FString Folder = UE::DreamSkill::Tests::ExampleRoot() / TEXT("CameraRig");
		FCompiledSet Set;
		TArray<FIssue> Issues;
		UDreamSkillSet* Asset = nullptr;
		const FString Output = TEXT("/Game/RigTest_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		if (!CompileSet(Folder / TEXT("CameraRig.dsks"), Set, Issues) || !PublishSet(Set, Output, false, Asset, Issues) || !Asset)
		{
			for (const auto& Issue : Issues) { AddError(Issue.File + TEXT(" ") + Issue.Diagnostic.Message); }
			return false;
		}
		TestTrue(TEXT("Minimal host without Stage assets"), Set.Backend == TEXT("Minimal") && Set.Stages.IsEmpty()
			&& Asset->Stages.IsEmpty() && Set.Tree.IsNone() && Set.Slots.Num() == 2);
		for (const FName Slot : { FName(TEXT("Orbit")), FName(TEXT("Dolly")) })
		{
			const auto* Skill = Asset->FindSkill(Slot);
			const auto* Action = Skill ? Skill->FindAction(TEXT("Cast")) : nullptr;
			if (!TestTrue(TEXT("Native camera and local policies"), Action && Skill->Entry == TEXT("Cast") && Action->DurationMs == 3600
				&& Action->View.bEnabled && Action->View.RecoverMs == 3400 && Action->CameraRig.bEnabled && Action->Stage.IsEmpty())) { return false; }
			const auto& Rig = Action->CameraRig;
			if (!TestTrue(TEXT("Endpoints and binding"), Rig.Keys.Num() >= 2 && Rig.Keys[0].TimeMs == 0 && Rig.Keys.Last().TimeMs == 3400
				&& Rig.Anchor == TEXT("Hero") && Action->Roles.FindRef(TEXT("Hero")) == TEXT("Self"))) { return false; }
			if (Slot == TEXT("Orbit"))
			{
				TestTrue(TEXT("Tracking, rail, focus and shake"), Rig.LookAt == Rig.Anchor && Rig.Pivot.Equals(FVector(0, 0, 125))
					&& Rig.Keys[0].OrbitDeg == 0.f && Rig.Keys.Last().OrbitDeg == 150.f
					&& Rig.Keys.ContainsByPredicate([](const auto& K) { return K.Ease == EEase::Smooth; })
					&& Rig.Keys.ContainsByPredicate([](const auto& K)
					{
						return K.Ease == EEase::Rail && K.ShakeCm > 0.f && K.FrequencyHz > 0.f && K.Rotation.Roll != 0.;
					}));
			}
			else
			{
				TestTrue(TEXT("Reversible manual channels"), Rig.LookAt.IsNone() && Rig.Pivot.IsZero() &&
					!Rig.Keys.ContainsByPredicate([](const auto& K)
					{
						return K.ShakeCm != 0.f || K.OrbitDeg != 0.f || (K.Ease != EEase::Linear && K.Ease != EEase::Step);
					}) && Rig.Keys[0].FOV != Rig.Keys[1].FOV && Rig.Keys[0].FocusCm != Rig.Keys[1].FocusCm
					&& Rig.Keys[0].Aperture != Rig.Keys[1].Aperture);
			}
		}
		const auto* Site = Set.CameraKeySources.Find(TEXT("Orbit.Cast.Crest"));
		FString Original;
		if (!TestTrue(TEXT("Local key source"), Site && !Site->bReadOnly && Site->File == TEXT("Orbit.dsk")
			&& FFileHelper::LoadFileToString(Original, *(Folder / Site->File)))) { return false; }
		const auto Time = Site->Values.FindRef(TEXT("Time"));
		TestEqual(TEXT("Marker spelling survives expansion"), Original.Mid(Time.Offset, Time.Length), FString(TEXT("@Crest")));
		return !HasAnyErrors();
	}

	static const FString View = TEXT("        View {\r\n            Mode = World\r\n            Enter = 10%\r\n")
		TEXT("            Return = 1500ms\r\n            Recover = 1900ms\r\n        }\r\n");
	static FString Fixture()
	{
		return FString(TEXT("Skill Glide {\r\n    Entry = Cast\r\n    Action Cast {\r\n        Duration = 2s\r\n"))
			+ View + TEXT("        CameraRig {\r\n            Anchor = Self\r\n            Keys {\r\n")
			TEXT("                First {\r\n                    Time = 0ms\r\n                    Position = (0cm, 600cm, 100cm)\r\n")
			TEXT("                    Rotation = (-5, -90, 3)\r\n                    Ease = Step\r\n                }\r\n")
			TEXT("                Last {\r\n                    Time  = @Stop-1f  // untouched\r\n")
			TEXT("                    Position = (-80cm, 400cm, 80cm)\r\n                    Aperture = 2.8\r\n")
			TEXT("                }\r\n            }\r\n        }\r\n        Markers { Stop = 1900ms }\r\n    }\r\n}");
	}

	static bool Compile(const FString& Body, FCompiledSet& Set, TArray<FIssue>& Issues, const FString& Slots = TEXT("Cam = Glide"))
	{
		return CompileDraft(FPaths::ProjectDir() / TEXT(".tmp/RigCompiler/Scene.dsks"), [&](const FString& Path, FString& Text)
		{
			if (Path.EndsWith(TEXT("/Scene.dsks"))) { Text = TEXT("SkillSet Scene { Skills { ") + Slots + TEXT(" } }"); return true; }
			if (Path.EndsWith(TEXT("/Glide.dsk"))) { Text = Body; return true; }
			if (Path.EndsWith(TEXT("/Derived.dsk"))) { Text = TEXT("Skill Derived : Glide { }"); return true; }
			return false;
		}, Set, Issues);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigSources, "DreamSkill.Compiler.CameraRig.Sources",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FRigSources::RunTest(const FString& Parameters)
	{
		const FString Source = Fixture();
		FCompiledSet Set;
		TArray<FIssue> Issues;
		if (!TestTrue(TEXT("Compile without any Stage dependency"), Compile(Source, Set, Issues))) { return false; }
		const auto& Skill = Set.Slots.FindChecked(TEXT("Cam"));
		const auto& Rig = Skill.Actions[0].CameraRig;
		if (!TestTrue(TEXT("Typed, ordered keys"), Rig.Keys.Num() == 2 && Rig.Keys[0].Ease == EEase::Step &&
			Rig.Keys[0].Rotation.Equals(FRotator(-5, -90, 3)) && Rig.Keys.Last().TimeMs == 1883)) { return false; }
		const auto* Site = Set.CameraKeySources.Find(TEXT("Cam.Cast.Last"));
		if (!TestTrue(TEXT("Writable CRLF source block"), Site && !Site->bReadOnly && Site->File == TEXT("Glide.dsk"))) { return false; }
		const auto Time = Site->Values.FindRef(TEXT("Time"));
		TestEqual(TEXT("Exact source range"), Source.Mid(Time.Offset, Time.Length), FString(TEXT("@Stop-1f")));
		auto Reject = [&](const TCHAR* What, auto Edit)
		{
			auto Copy = Skill;
			Edit(Copy.Actions[0]);
			FString Error;
			TestTrue(What, !Copy.Validate(Error) && Error.Contains(TEXT("CameraRig")));
		};
		Reject(TEXT("Bad snapshot mode"), [](auto& A) { A.CameraRig.Keys[0].Ease = static_cast<EEase>(255); });
		Reject(TEXT("Corrupt lens"), [](auto& A) { A.CameraRig.Keys[0].FocusCm = std::numeric_limits<float>::quiet_NaN(); });
		Reject(TEXT("Invalid angle"), [](auto& A) { A.CameraRig.Keys[0].Rotation.Roll = std::numeric_limits<double>::infinity(); });
		Reject(TEXT("Repeated IDs"), [](auto& A) { A.CameraRig.Keys[1].Id = A.CameraRig.Keys[0].Id; });
		Reject(TEXT("After viewer release"), [](auto& A) { A.CameraRig.Keys[1].TimeMs = 1901; });
		Reject(TEXT("Dual camera sources"), [](auto& A) { A.Stage = TEXT("Other.dstage"); });
		Reject(TEXT("Missing View"), [](auto& A) { A.View.bEnabled = false; });
		if (!TestTrue(TEXT("Two slots sharing a definition"), Compile(Source, Set, Issues, TEXT("Cam = Glide\n Twin = Glide")))) { return false; }
		TestTrue(TEXT("Aliased key is navigation-only"), Set.CameraKeySources.FindChecked(TEXT("Twin.Cast.Last")).bReadOnly);
		if (!TestTrue(TEXT("Inherited rig"), Compile(Source, Set, Issues, TEXT("Cam = Derived")))) { return false; }
		const auto& Inherited = Set.CameraKeySources.FindChecked(TEXT("Cam.Cast.Last"));
		TestTrue(TEXT("Base declaration retained"), Inherited.bReadOnly && Inherited.File == TEXT("Glide.dsk"));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigDiagnostics, "DreamSkill.Compiler.CameraRig.Diagnostics",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FRigDiagnostics::RunTest(const FString& Parameters)
	{
		FCompiledSet Set;
		Set.SetId = TEXT("Unchanged");
		TArray<FIssue> Issues;
		auto Reject = [&](const FString& Before, const FString& After, const TCHAR* Where, const TCHAR* Code = TEXT("DSK4104"))
		{
			const FString Source = Fixture().Replace(*Before, *After, ESearchCase::CaseSensitive);
			const int32 Offset = Source.Find(Where, ESearchCase::CaseSensitive);
			int32 Line = 1;
			for (int32 I = 0; I < Offset; ++I) { if (Source[I] == '\n') { ++Line; } }
			const bool bBuilt = Compile(Source, Set, Issues);
			TestTrue(After + TEXT(" rejected at ") + Where, Offset != INDEX_NONE && !bBuilt && Set.SetId == TEXT("Unchanged")
				&& Issues.Num() == 1 && Issues[0].File.EndsWith(TEXT("/Glide.dsk")) && Issues[0].Diagnostic.Code == Code
				&& Issues[0].Diagnostic.Span.Line == Line && Issues[0].Diagnostic.Span.Column > 0);
		};
		Reject(View, TEXT(""), TEXT("CameraRig {"));
		Reject(View, View + TEXT("        Stage = \"Another.dstage\"\n"), TEXT("CameraRig {"));
		Reject(View, View + TEXT("        Timeline {\n            camera\n                0ms push 1cm over 1s\n        }\n"), TEXT("0ms push"));
		Reject(TEXT("Anchor = Self"), TEXT("Anchor = None"), TEXT("Anchor = None"));
		Reject(TEXT("Anchor = Self"), TEXT("Anchor = Self\n            Pivot = (1cm, 2cm, 3)"), TEXT("Pivot = "));
		Reject(TEXT("Time = 0ms"), TEXT("Time = 1ms"), TEXT("Time = 1ms"));
		Reject(TEXT("@Stop-1f"), TEXT("0.4ms"), TEXT("Time  = "));
		Reject(TEXT("@Stop-1f"), TEXT("1901ms"), TEXT("Time  = "));
		Reject(TEXT("@Stop-1f"), TEXT("@Unknown"), TEXT("Time  = "), TEXT("DSK3101"));
		Reject(TEXT("Position = (-80cm, 400cm, 80cm)"), TEXT(""), TEXT("Last {"));
		Reject(TEXT("(-80cm, 400cm, 80cm)"), TEXT("(1cm, 2cm, 3s)"), TEXT("Position = (1cm"));
		Reject(TEXT("(-5, -90, 3)"), TEXT("(0, 0, 3601)"), TEXT("Rotation = "));
		Reject(TEXT("Ease = Step"), TEXT("Ease = Cubic"), TEXT("Ease = Cubic"));
		for (const TCHAR* Invalid : { TEXT("FOV = 180"), TEXT("Focus = 0cm"), TEXT("Aperture = 0.5"), TEXT("Aperture = 33"),
			TEXT("Shake = 101cm"), TEXT("Frequency = -1"), TEXT("Orbit = 3601"), TEXT("Unsupported = 1") })
		{
			Reject(TEXT("Aperture = 2.8"), Invalid, Invalid);
		}
		return !HasAnyErrors();
	}
}
#endif
