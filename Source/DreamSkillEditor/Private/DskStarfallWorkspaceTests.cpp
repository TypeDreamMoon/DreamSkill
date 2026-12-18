// Copyright DreamMoon. All Rights Reserved.

#include "DskSkillProperties.h"
#include "SDskPreview.h"
#include "SDskTimeline.h"
#include "SDskWorkspace.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStarfallPreview, "DreamSkill.Editor.Workspace.Starfall",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FStarfallPreview::RunTest(const FString&)
	{
		using EPolicy = EDreamSkillViewPolicy;
		const auto Panel = SNew(SDskWorkspace);
		if (!TestTrue(TEXT("Load the Starfall action and mannequin"), Panel->OpenStarfall()))
		{
			for (const auto& Issue : Panel->Document->Diagnostics()) { AddError(Issue.Diagnostic.Message); }
			AddError(Panel->Status);
			return false;
		}
		const auto Preview = Panel->Preview;
		auto& Lane = *Panel->Timeline;
		auto& Document = *Panel->Document;
		const auto Fingerprint = Document.Set().Fingerprint;
		const auto& Sample = Preview->ViewerSample();
		TestTrue(TEXT("Track the authored charge shot"), Preview->ViewerCamera() && Preview->LayerCount == 1
			&& Preview->PoseError.IsEmpty() && Panel->PositionMs == 1200 && Sample.bActive && Sample.Exposure == -1.5f
			&& Sample.bHideHUD && Sample.bBlockLook && Sample.bBlockMove);
		const float ChargeFov = Preview->ViewAngle();
		const float OverrideEV = Preview->ViewEV();
		Preview->SetViewPolicy(EPolicy::World);
		const float WorldEV = Preview->ViewEV();
		TestTrue(TEXT("World keeps stage framing without override"), ChargeFov == Preview->ViewAngle()
			&& Sample.Exposure == 0.f && Sample.bActive && FMath::IsNearlyEqual(OverrideEV - WorldEV, 1.5f));
		Preview->SetViewPolicy(EPolicy::Override);

		const auto Geo = FGeometry::MakeRoot(FVector2f(1136, 320), FSlateLayoutTransform());
		const TSet<FKey> Down{ EKeys::LeftMouseButton };
		for (int32 Ms : { 350, 1200, 2600, 2750, 2800, 3400 })
		{
			const FVector2f Point(Lane.X(Geo, Ms), Lane.ViewTop() + Lane.RowHeight * .5f);
			const FPointerEvent Click(0, Point, Point, Down, EKeys::LeftMouseButton, 0, FModifierKeysState());
			Lane.OnMouseButtonDown(Geo, Click);
			Lane.OnMouseButtonUp(Geo, Click);
			TestEqual(TEXT("Exact marker seek in the viewer lane"), Panel->PositionMs, Ms);
			if (Ms == 2600) { TestTrue(TEXT("Release remains in override"), Sample.Exposure == -1.5f && Preview->ViewAngle() != ChargeFov); }
			if (Ms == 2800)
			{
				TestTrue(TEXT("Battlefield before recovery"), Sample.bActive && Sample.bBlockMove && Preview->ViewerCamera()
					&& Sample.Exposure == 0.f && Preview->ViewEV() == WorldEV);
			}
		}
		TestTrue(TEXT("Recover releases camera, HUD and input"), !Sample.bActive && !Sample.bBlockMove && !Sample.bBlockLook
			&& !Sample.bHideHUD && !Preview->ViewerCamera());
		const float FreeFov = Preview->ViewAngle();
		Panel->Seek(400);
		TestTrue(TEXT("Reverse seek samples the fade from absolute time"), Preview->ViewerCamera() && FMath::IsNearlyEqual(Sample.Exposure, -.75f));
		Preview->SetViewPolicy(EPolicy::Short);
		Panel->Seek(349);
		TestTrue(TEXT("Short version begins in world"), Preview->ViewerCamera() && Sample.bActive && Sample.Exposure == 0.f);
		Panel->Seek(350);
		TestTrue(TEXT("Short version is half-open"), !Preview->ViewerCamera() && !Sample.bActive && Preview->ViewAngle() == FreeFov);
		Preview->SetViewPolicy(EPolicy::Off);
		Panel->Seek(1200);
		TestTrue(TEXT("Off keeps the action pose, no camera or exposure"), !Sample.bActive && !Preview->ViewerCamera()
			&& Preview->ViewAngle() == FreeFov && Preview->ViewEV() == WorldEV && Preview->LayerCount == 1);
		TestTrue(TEXT("All preview modes leave the skill alone"), !Document.Dirty() && Document.Set().Fingerprint == Fingerprint);

		FSkillProperties Sheet;
		FString Error;
		if (!TestTrue(TEXT("Open viewer properties"), Sheet.Open(Document, Panel->Selected, Error))) { return false; }
		int32 Exposure = INDEX_NONE;
		for (const auto& Group : Sheet.Groups())
		{
			for (const int32 Index : Group.Fields)
			{
				if (Sheet.Field(Index).Key == TEXT("Exposure")) { Exposure = Index; }
			}
		}
		if (!TestTrue(TEXT("View.Exposure editable"), Exposure != INDEX_NONE)) { return false; }
		TestTrue(TEXT("Out-of-bounds EV rejected atomically"), !Sheet.Apply(Document, {{Exposure, TEXT("9")}}, Error) && !Document.Dirty());
		TestTrue(TEXT("Change viewer definition"), Sheet.Apply(Document, {{Exposure, TEXT("-2")}}, Error));
		Panel->Refresh();
		Preview->SetViewPolicy(EPolicy::Authored);
		Panel->Seek(1200);
		TestTrue(TEXT("Preview reflects the validated draft"), Sample.Exposure == -2.f && FMath::IsNearlyEqual(Preview->ViewEV(), WorldEV + 2.f));
		TestTrue(TEXT("Undo restores source"), Document.Undo() && !Document.Dirty() && Document.Set().Fingerprint == Fingerprint);
		Panel->Select(NAME_None, 0);
		TestTrue(TEXT("Deselect clears local override"), !Sample.bActive && !Preview->ViewerCamera() && Preview->ViewEV() == WorldEV);
		Panel->ClosePanes();
		return !HasAnyErrors();
	}
}
#endif
