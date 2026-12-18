// Copyright DreamMoon. All Rights Reserved.

#include "DskRigEdit.h"
#include "DskWorkspace.h"
#include "SDskRigPanel.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Tests
{
	static bool OpenRig(FAutomationTestBase& Test, FWorkspace& Doc)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		FString Error;
		const auto* Action = Plugin && Doc.Open(Plugin->GetBaseDir() / TEXT("Examples/CameraRig/CameraRig.dsks"), Error)
			? Doc.FindAction(TEXT("Orbit.Cast")) : nullptr;
		return Test.TestTrue(TEXT("Open camera example drafts"), Action && Action->CameraRig.Keys.Num() == 6 &&
			Doc.FindAction(TEXT("Dolly.Cast")) && Doc.FindAction(TEXT("Dolly.Cast"))->CameraRig.Keys.Num() == 5);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigEditRoundTrip, "DreamSkill.Editor.CameraRig.WriteKeys",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRigEditRoundTrip::RunTest(const FString&)
	{
		FWorkspace Doc;
		if (!OpenRig(*this, Doc)) { return false; }
		const FName State = TEXT("Dolly.Cast");
		const FString File = TEXT("Dolly.dsk");
		const FString Original = Doc.Draft(File).Replace(TEXT("\r\n"), TEXT("\n")).Replace(TEXT("\n"), TEXT("\r\n"))
			.Replace(TEXT("Time = @Close"), TEXT("Time = @Close // keep"))
			.Replace(TEXT("FOV = 44"), TEXT("FOV = 44 // lens"))
			.Replace(TEXT("Aperture = 2.8\r\n"), TEXT("// optional aperture\r\n"));
		FString Error;
		if (!Doc.ApplyDraft(File, Original, Error)) { AddError(Error); return false; }
		const FString Fingerprint = Doc.Set().Fingerprint;
		auto Keys = Doc.FindAction(State)->CameraRig.Keys;
		Keys[1].TimeMs = 1120;
		Keys[2].FOV = 61.5f;
		Keys[2].Aperture = 2.25f;
		Keys[2].Rotation = FRotator(-3.5, 179, 720);
		Keys[2].Ease = EDreamSkillCameraEase::Step;
		Keys[3].Position = FVector(-12, 155.5, 30);
		Keys.Swap(0, 4); // Caller order is independent from source order.
		if (!RigEdit::WriteKeys(Doc, State, Fingerprint, Keys, Error)) { AddError(Error); return false; }
		const FString Edited = Doc.Text();
		TestTrue(TEXT("Replace only changed fields, preserve marker expressions, unrelated blocks, comments and CRLF"),
			Doc.Current() == File && Doc.MatchesDisk(File) && Edited.Contains(TEXT("Time = 1120ms\r\n")) &&
			Edited.Contains(TEXT("Time = @Close // keep\r\n")) && Edited.Contains(TEXT("Time = @Recover\r\n")) &&
			Edited.Contains(TEXT("FOV = 61.5 // lens\r\n")) && Edited.Contains(TEXT("// optional aperture\r\n")) &&
			Edited.Contains(TEXT("Aperture = 2.25\r\n")) && Edited.Contains(TEXT("Rotation = (-3.5, 179, 720)")) &&
			Edited.Contains(TEXT("Position = (-12cm, 155.5cm, 30cm)")) && Edited.Contains(TEXT("Ease = Step")) &&
			!Edited.Replace(TEXT("\r\n"), TEXT("")).Contains(TEXT("\n")));
		TestTrue(TEXT("One undo restores the entire import and the source fingerprint"),
			Doc.Undo() && Doc.Set().Fingerprint == Fingerprint && Doc.Text().Equals(Original, ESearchCase::CaseSensitive) &&
			Doc.Undo(true) && Doc.Text().Equals(Edited, ESearchCase::CaseSensitive));
		TestTrue(TEXT("Stale viewport cannot overwrite import"),
			!RigEdit::MoveKey(Doc, State, Fingerprint, TEXT("Close"), FVector(0,2,3), Error) &&
			!Error.IsEmpty() && Doc.Text().Equals(Edited, ESearchCase::CaseSensitive));
		if (!RigEdit::MoveKey(Doc, State, Doc.Set().Fingerprint, TEXT("Close"), FVector(5,6,7), Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Viewport changes only one local position"), Doc.Text().Equals(
			Edited.Replace(TEXT("(0cm, 460cm, 122cm)"), TEXT("(5cm, 6cm, 7cm)")), ESearchCase::CaseSensitive));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigEditReject, "DreamSkill.Editor.CameraRig.ConflictAndBounds",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRigEditReject::RunTest(const FString&)
	{
		FWorkspace Doc;
		if (!OpenRig(*this, Doc)) { return false; }
		const FName State = TEXT("Orbit.Cast");
		const FString Fingerprint = Doc.Set().Fingerprint;
		const auto Original = Doc.FindAction(State)->CameraRig.Keys;
		FString Error;
		auto Reject = [&](auto Change)
		{
			auto Keys = Original;
			Change(Keys);
			return !RigEdit::WriteKeys(Doc, State, Fingerprint, Keys, Error) && !Error.IsEmpty() &&
				Doc.Set().Fingerprint == Fingerprint && !Doc.Dirty() && Doc.Current() == TEXT("CameraRig.dsks");
		};
		TestTrue(TEXT("Reject missing start, duplicate times, duplicate names, injected tokens and overrun"),
			Reject([](auto& K) { K[0].TimeMs = 1; }) && Reject([](auto& K) { K[1].TimeMs = K[2].TimeMs; }) &&
			Reject([](auto& K) { K[1].Id = K[0].Id; }) && Reject([](auto& K) { K[1].Id = TEXT("Bad }"); }) &&
			Reject([](auto& K) { K.Last().TimeMs = 3401; }) && Reject([](auto& K) { K.SetNum(1); }));
		TestTrue(TEXT("Reject invalid lens and motion data without modifying history"),
			Reject([](auto& K) { K[1].FOV = 180; }) && Reject([](auto& K) { K[1].FrequencyHz = 0; }) &&
			Reject([](auto& K) { K[1].Position.Z = 1000001.; }) && !Doc.Undo());
		const FString Set = Doc.Current();
		const FString Aliased = Doc.Text().Replace(TEXT("Orbit = Orbit"), TEXT("Orbit = Orbit\n        Shared = Orbit"));
		if (!Doc.ApplyDraft(Set, Aliased, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Reject conflicting and shared source edits"),
			!RigEdit::WriteKeys(Doc, State, Fingerprint, Original, Error) &&
			!RigEdit::MoveKey(Doc, State, Doc.Set().Fingerprint, TEXT("Lift"), FVector(5,6,7), Error) &&
			Doc.Undo() && !Doc.Dirty() && Doc.Undo(true));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigPanelWorkflow, "DreamSkill.Editor.CameraRig.Panel",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRigPanelWorkflow::RunTest(const FString&)
	{
		auto Doc = MakeShared<FWorkspace>();
		if (!OpenRig(*this, *Doc)) { return false; }
		const FName State = TEXT("Orbit.Cast");
		auto Panel = SNew(SDskRigPanel);
		int32 Changed = 0, Jumps = 0;
		FName Pick;
		Panel->OnChanged = [&] { ++Changed; Panel->Configure(Doc, State); };
		Panel->OnJump = [&](int32 Ms) { ++Jumps; Panel->Sample(Ms); };
		Panel->OnPick = [&](FName Id) { Pick = Id; };
		Panel->Configure(Doc, State);
		Panel->SelectKey(TEXT("Crest"));
		TestTrue(TEXT("External selection does not bounce to viewport"), Jumps == 0 && Pick.IsNone() && Panel->Edited.TimeMs == 1250);
		Panel->Sample(900);
		Panel->Add();
		if (!TestTrue(TEXT("Insert an interpolated key at the playhead"), Changed == 1 && Jumps == 1 &&
			Panel->Rig.Keys.Num() == 7 && Panel->Edited.TimeMs == 900 && Pick == Panel->Selected)) { AddError(Panel->Status); return false; }
		Panel->Edited.ShakeCm = 2;
		Panel->Edited.FrequencyHz = 10;
		Panel->Edited.OrbitDeg = 90;
		Panel->bPending = true;
		Panel->Apply();
		TestTrue(TEXT("Apply shake and orbit together"), Changed == 2 && !Panel->HasPending() &&
			Panel->Edited.ShakeCm == 2 && Panel->Edited.FrequencyHz == 10 && Panel->Edited.OrbitDeg == 90);
		Panel->Remove();
		TestTrue(TEXT("Remove then undo restores a single key"), Changed == 3 && Panel->Rig.Keys.Num() == 6 && Doc->Undo() &&
			Doc->FindAction(State)->CameraRig.Keys.Num() == 7);
		Panel->Configure(Doc, State);
		Panel->Edited.FOV = 55;
		Panel->bPending = true;
		Doc->Edit(Doc->Text() + TEXT("\n// concurrent change\n"));
		Panel->Configure(Doc, State);
		Panel->Apply();
		TestTrue(TEXT("Stale inspector preserves both sources"), Panel->HasPending() && !Panel->Status.IsEmpty() &&
			Doc->Text().Contains(TEXT("// concurrent change")) && Changed == 3);
		Panel->Reload();
		TestFalse(TEXT("Explicit reload clears pending state"), Panel->HasPending());
		return !HasAnyErrors();
	}
}
#endif
