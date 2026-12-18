// Copyright DreamMoon. All Rights Reserved.

#include "SDskRoles.h"
#include "SDskWorkspace.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Docking/SDockTab.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoleDiagnostics, "DreamSkill.Editor.Workspace.RoleDiagnostics",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRoleDiagnostics::RunTest(const FString&)
	{
		const auto Panel = SNew(SDskWorkspace);
		if (!TestTrue(TEXT("Open unanimated door example"), Panel->OpenMinimal())) { return false; }
		const auto Inspector = Panel->Roles;
		const FTabId Id(TEXT("DreamSkill.Roles"));
		auto Tab = Panel->PaneManager->FindExistingLiveTab(Id);
		if (!TestTrue(TEXT("Native role panel"), Tab && Panel->ViewMode == SDskWorkspace::EView::Roles
			&& Inspector->Selected == TEXT("Unlock.Open") && Inspector->Local.Num() == 3)) { return false; }
		const auto Hinge = Inspector->Local[2];
		TestTrue(TEXT("Component, source and write access"), Hinge.Name == TEXT("Hinge") && Hinge.Source == TEXT("DoorHinge")
			&& Hinge.Kind == EDreamSkillRoleKind::Component && Hinge.Access == EDreamSkillRoleAccess::Write
			&& Hinge.SourceFile == TEXT("OpenDoor.dsk") && Hinge.SourceLine > 0);
		Panel->Seek(120);
		if (!Inspector->bInPIE)
		{
			TestTrue(TEXT("No fake owner or clock on scrub"), Inspector->Hosts.IsEmpty()
				&& Inspector->Clock(0, TEXT("Action")) == TEXT("—") && Inspector->Clock(0, TEXT("Replay")) == TEXT("—"));
		}
		Inspector->OnReveal(Hinge);
		TestTrue(TEXT("Role source navigation"), Panel->Document->Current() == Hinge.SourceFile
			&& Panel->Caret == Hinge.SourceLine && Panel->ViewMode == SDskWorkspace::EView::Source);
		Panel->FocusPane(SDskWorkspace::EPane::Roles);
		Panel->Visit(TEXT("Ward.Protect"));
		TestTrue(TEXT("Switch to instant passive in the same pane"), Panel->ViewMode == SDskWorkspace::EView::Roles
			&& Inspector->Local.Num() == 1 && Inspector->Local[0].Name == TEXT("Hero") && !Panel->Document->Dirty());
		Tab->RequestCloseTab();
		Tab.Reset();
		Panel->FocusPane(SDskWorkspace::EPane::Roles);
		TestTrue(TEXT("Closed role tab can be reopened"), Panel->PaneManager->FindExistingLiveTab(Id).IsValid());

		// Work only on the in-memory set. A legacy symbol is not a typed declaration.
		const auto Doc = Panel->Document;
		if (!TestTrue(TEXT("Select set source"), Doc->Select(TEXT("Minimal.dsks")))) { return false; }
		Doc->Edit(Doc->Text().Replace(TEXT("Backend = Minimal"),
			TEXT("Backend = Minimal\n    Roles {\n        Primary = Object(Self)\n        Legacy = Self\n    }")));
		if (!TestTrue(TEXT("Compile set-scope roles"), Doc->Valid())) { return false; }
		Panel->Select(TEXT("Unlock.Open"), 0);
		TestTrue(TEXT("Set and action scopes remain distinct"), Inspector->Shared.Num() == 1
			&& Inspector->Shared[0].Name == TEXT("Primary") && Inspector->Local.Num() == 3);
		Panel->Select(NAME_None, 0);
		TestTrue(TEXT("No stale action declarations while idle"), !Inspector->bHasAction && Inspector->Local.IsEmpty()
			&& Inspector->Shared.Num() == 1 && Doc->Undo() && !Doc->Dirty());
		Panel->ClosePanes();
		return !HasAnyErrors();
	}
}
#endif
