// Copyright DreamMoon. All Rights Reserved.

#include "DskStudioPreferences.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"

namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStudioPreferencesTest, "DreamSkill.Editor.Preferences",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FStudioPreferencesTest::RunTest(const FString&)
	{
		using Cmd = EStudioCommand;
		FStudioPreferences User;
		FString Error;
		const FInputChord Open(EModifierKey::Control, EKeys::O);
		const FInputChord Save(EModifierKey::Control, EKeys::S);
		const FInputChord Temp(EModifierKey::Control, EKeys::J);
		TestTrue(TEXT("Ctrl+Shift+S remains distinct from Ctrl+S"), User.Find(Save) == Cmd::Save &&
			User.Find(FInputChord(EKeys::S, true, true, false, false)) == Cmd::SaveAll);
		TestFalse(TEXT("Reject duplicate"), User.Bind(Cmd::Open, Save, Error));
		TestTrue(TEXT("Name collision and retain old key"), Error.Contains(FStudioPreferences::Title(Cmd::Save)) && User.Chord(Cmd::Open) == Open);
		TestFalse(TEXT("No bare letters for file commands"), User.Bind(Cmd::Save, EKeys::S, Error));
		TestFalse(TEXT("Protect clipboard"), User.Bind(Cmd::Save, FInputChord(EModifierKey::Control, EKeys::C), Error));
		TestFalse(TEXT("Protect undo"), User.Bind(Cmd::Back, FInputChord(EModifierKey::Control, EKeys::Z), Error));
		TestFalse(TEXT("Protect gestures"), User.Bind(Cmd::Play, EKeys::Escape, Error));
		TestFalse(TEXT("Reject modifiers alone"), User.Bind(Cmd::Play, EKeys::LeftControl, Error));
		TestTrue(TEXT("Swap file commands and remap play"), User.Bind(Cmd::Open, Temp, Error) && User.Bind(Cmd::Save, Open, Error)
			&& User.Bind(Cmd::Open, Save, Error) && User.Bind(Cmd::Play, EKeys::P, Error) && Error.IsEmpty());
		User.Layout = EStudioLayout::Presentation;
		User.Speed = .25f;
		User.bLoop = true;
		User.bSnap = false;
		User.bMagnet = false;

		FConfigFile Scratch;
		User.Save(Scratch);
		FStudioPreferences Restored;
		Restored.Load(Scratch);
		TestTrue(TEXT("Private config retains swaps"), Restored.Find(Save) == Cmd::Open && Restored.Find(Open) == Cmd::Save &&
			Restored.Find(EKeys::P) == Cmd::Play && Restored.Find(EKeys::SpaceBar) == Cmd::Count);
		TestTrue(TEXT("Local layout and transport"), Restored.Layout == EStudioLayout::Presentation && Restored.Speed == .25f &&
			Restored.bLoop && !Restored.bSnap && !Restored.bMagnet);
		Scratch.SetString(TEXT("DreamSkill.Workspace"), TEXT("Save"), TEXT("Ctrl+S"));
		Restored.Load(Scratch);
		TestTrue(TEXT("Duplicate in config resets only bindings"), Restored.Find(Save) == Cmd::Save && Restored.Find(Open) == Cmd::Open &&
			Restored.Find(EKeys::SpaceBar) == Cmd::Play && Restored.Layout == EStudioLayout::Presentation);
		Scratch.SetString(TEXT("DreamSkill.Workspace"), TEXT("Layout"), TEXT("Unknown"));
		Scratch.SetFloat(TEXT("DreamSkill.Workspace"), TEXT("Speed"), -2.f);
		Scratch.SetString(TEXT("DreamSkill.Workspace"), TEXT("Open"), TEXT("Ctrl+BadKey"));
		Restored.Load(Scratch);
		TestTrue(TEXT("Bad preferences fall back safely"), Restored.Layout == EStudioLayout::Authoring && Restored.Speed == 1.f &&
			Restored.Find(Open) == Cmd::Open && !Restored.bMagnet);
		return !HasAnyErrors();
	}
}
#endif
