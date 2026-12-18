// Copyright DreamMoon. All Rights Reserved.

#include "DskSkillProperties.h"
#include "SDskPreview.h"
#include "SDskTimeline.h"
#include "SDskWorkspace.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStarfallSpace, "DreamSkill.Editor.Workspace.StarfallSpace",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FStarfallSpace::RunTest(const FString&)
	{
		using EPolicy = EDreamSkillViewPolicy;
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		FWorkspace Document;
		FString Error;
		if (!TestTrue(TEXT("Compile Starfall"), Plugin && Document.Open(Plugin->GetBaseDir() / TEXT("Examples/Starfall/Starfall.dsks"), Error)
			&& Document.Valid())) { return false; }
		const FName State(TEXT("Ultimate.Cast"));
		const auto* Action = Document.FindAction(State);
		if (!TestTrue(TEXT("Space declaration and viewer"), Action && Action->Space.bEnabled && Action->View.bEnabled)) { return false; }
		const FString Fingerprint = Document.Set().Fingerprint;
		const auto Preview = SNew(SDskPreview);
		Preview->Configure(Document, State);
		if (!TestTrue(TEXT("Bind preview scene"), Preview->LoadMannequin())) { return false; }
		const auto Lane = SNew(SDskTimeline);
		Lane->Populate(Action, Document.Set().FrameRate, Preview->Shots().Markers());
		Lane->ReadSpaceDemo = [Preview](int32 At) { return Preview->SpaceSample(At); };
		Lane->OnSeek = [Preview](int32 At) { Preview->Sample(At); };
		TestTrue(TEXT("Space lane has its own row"), Lane->Space.bEnabled && Lane->PairTop() == Lane->SpaceTop() + Lane->RowHeight);
		const auto Geo = FGeometry::MakeRoot(FVector2f(1110, 360), FSlateLayoutTransform());
		const TSet<FKey> Down{EKeys::LeftMouseButton};
		auto Click = [&](int32 At)
		{
			const FVector2f Point(Lane->X(Geo, At) + 2.f, Lane->SpaceTop() + 10.f);
			const FPointerEvent Event(0, Point, Point, Down, EKeys::LeftMouseButton, 0, FModifierKeysState());
			Lane->OnMouseButtonDown(Geo, Event);
			Lane->OnMouseButtonUp(Geo, Event);
			TestEqual(TEXT("Snap near authored entry or return"), Preview->TimeMs, At);
		};
		Click(350);
		TestTrue(TEXT("Exact half-open space interval"), !Lane->ReadSpaceDemo(349).bInside && Lane->ReadSpaceDemo(350).bInside
			&& Lane->ReadSpaceDemo(2749).bInside && !Lane->ReadSpaceDemo(2750).bInside);
		Click(2750);
		TestTrue(TEXT("Camera survives return to the battlefield"), Preview->ViewerCamera() && Preview->ViewerSample().Exposure == 0.f);
		Preview->Sample(1200);
		const float Fov = Preview->ViewAngle();
		Preview->SetViewPolicy(EPolicy::Full);
		const auto Full = Preview->SpaceSample(1200);
		Preview->SetViewPolicy(EPolicy::LowBudget);
		const auto Budget = Preview->SpaceSample(1200);
		TestTrue(TEXT("Both sizes use the same action frame"), Full.bInside && Budget.bInside && Full.Size == FIntPoint(960, 540)
			&& Budget.Size == FIntPoint(480, 270) && Preview->TimeMs == 1200 && Preview->ViewAngle() == Fov);
		Preview->SetSpaceReady(false);
		const auto Failed = Preview->SpaceSample(1200);
		TestTrue(TEXT("Missed entry uses the declared world fallback"), Failed.bFallback && !Failed.bInside && Failed.LocalPolicy == EPolicy::World
			&& Preview->ViewerCamera() && Preview->ViewerSample().Exposure == 0.f);
		// Exercise a different declaration on the preview copy, never on the source file.
		Preview->Action.Space.Fallback = EDreamSkillSpaceFallback::Short;
		Preview->Sample(1200);
		TestTrue(TEXT("Short fallback has already returned its camera"), !Preview->ViewerCamera()
			&& Preview->SpaceSample(1200).LocalPolicy == EPolicy::Short && !Preview->ViewerSample().bActive);
		Preview->Action.Space.Fallback = EDreamSkillSpaceFallback::World;
		Preview->SetSpaceReady(true);
		Preview->SkipLocalView(true);
		TestTrue(TEXT("Skip releases only local presentation"), Preview->TimeMs == 1200 && Preview->SpaceSample(1200).bSkipped
			&& !Preview->ViewerCamera() && !Preview->ViewerSample().bBlockMove && !Preview->ViewerSample().bHideHUD);
		Preview->Sample(800);
		TestTrue(TEXT("Backward seek before skip"), Preview->ViewerCamera() && Preview->SpaceSample(800).bInside);
		Preview->Sample(2800);
		TestTrue(TEXT("Impact remains on the original action"), !Preview->ViewerCamera() && Preview->LayerCount == 1
			&& Lane->Rows.ContainsByPredicate([](const FDreamSkillClip& Clip) { return Clip.Track == TEXT("hit") && Clip.StartMs == 2800; }));
		Preview->SkipLocalView(false);
		TestTrue(TEXT("Clear skip without resetting the playhead"), Preview->TimeMs == 2800 && Preview->ViewerCamera());
		for (const auto Policy : { EPolicy::World, EPolicy::Override, EPolicy::Short, EPolicy::Off })
		{
			Preview->SetViewPolicy(Policy);
			Preview->Sample(1200);
			TestFalse(TEXT("Explicit local mode issues no scene request"), Preview->SpaceSample(1200).bRequested);
			TestTrue(TEXT("Local camera and exposure unchanged"), Preview->ViewerCamera() == (Policy == EPolicy::World || Policy == EPolicy::Override)
				&& Preview->ViewerSample().Exposure == (Policy == EPolicy::Override ? -1.5f : 0.f));
		}
		Preview->Configure(Document, NAME_None);
		Lane->Populate(nullptr, 60);
		TestTrue(TEXT("Clear space on deselect"), !Lane->Space.bEnabled && Preview->SpaceStatus().IsEmpty()
			&& !Document.Dirty() && Fingerprint == Document.Set().Fingerprint);
		return !HasAnyErrors();
	}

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
