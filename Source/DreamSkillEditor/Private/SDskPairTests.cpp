// Copyright DreamMoon. All Rights Reserved.

#include "SDskPair.h"
#include "DskPairHandles.h"
#include "SDskTimeline.h"
#include "SDskWorkspace.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Docking/SDockTab.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPairHandleDrag, "DreamSkill.Editor.Workspace.PairHandles",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FPairHandleDrag::RunTest(const FString&)
	{
		// A perspective view from +Z, looking down at the ground. The actor is
		// 80 cm away at Align and has been pulled 60 cm toward the hero at Commit.
		const FMatrix Projection(FPlane(2., 0., 0., 0.), FPlane(0., 2., 0., 0.),
			FPlane(0., 0., 0., -1.), FPlane(0., 0., 1., 400.));
		const FIntRect Bounds(0, 0, 800, 800);
		FDskPairHandles Handles;
		Handles.Project(Bounds, Bounds, Projection, FVector(20., 0., 0.), FVector(-14., 0., 0.));
		FDskPairDrag Drag;
		FVector Offset(80., 0., 0.);
		double Yaw = 180.;
		TestFalse(TEXT("Leave blank space for camera controls"), Drag.Begin(Handles, FVector2D(15., 15.), Offset, Yaw));
		TestTrue(TEXT("Grab the foot after the pull"), Drag.Begin(Handles, Handles.Foot, Offset, Yaw) && !Drag.bRotate);
		TestTrue(TEXT("Invert existing pull displacement"), Drag.Update(FVector2D(480., 400.), Offset, Yaw)
			&& Offset.Equals(FVector(100., 0., 0.), .1) && Yaw == 180.);
		TestTrue(TEXT("Grab arrow"), Drag.Begin(Handles, Handles.Arrow, Offset, Yaw) && Drag.bRotate);
		TestTrue(TEXT("Rotate around displayed foot"), Drag.Update(FVector2D(440., 320.), Offset, Yaw)
			&& FMath::IsNearlyEqual(Yaw, 90., .1) && Offset.Equals(FVector(100., 0., 0.), .1));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPairWorkspace, "DreamSkill.Editor.Workspace.Paired",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FPairWorkspace::RunTest(const FString&)
	{
		const auto Panel = SNew(SDskWorkspace);
		if (!TestTrue(TEXT("Open Moon with real templates"), Panel->OpenPaired()))
		{
			AddError(Panel->Status + TEXT(" ") + Panel->Paired->Issue);
			return false;
		}
		auto& Pair = *Panel->Paired;
		auto& Lane = *Panel->Timeline;
		const FTabId TabId(TEXT("DreamSkill.Pair"));
		const auto Tab = Panel->PaneManager->FindExistingLiveTab(TabId);
		TestTrue(TEXT("Shared preview world and distinct skeleton instances"), Tab && Pair.HasBodies()
			&& Pair.Source(0).Mesh != Pair.Source(1).Mesh && Pair.Source(0).Sequence && Pair.Source(1).Sequence);
		TestTrue(TEXT("Native paired tab at commit"), Panel->ViewMode == SDskWorkspace::EView::Pair
			&& Panel->Selected == TEXT("Moon.PairUp") && Panel->PositionMs == 800 && Lane.PairSpec.bEnabled);
		const auto Geo = FGeometry::MakeRoot(FVector2f(1088, 320), FSlateLayoutTransform());
		const TSet<FKey> Buttons{EKeys::LeftMouseButton};
		auto Mouse = [&](float X, int32 Row)
		{
			const FVector2f Point(X, Lane.PairTop() + (Row + .5f) * Lane.RowHeight);
			return FPointerEvent(0, Point, Point, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState());
		};
		const auto Frozen = Pair.Pose.From;
		Lane.OnMouseButtonDown(Geo, Mouse(56, 0));
		Lane.OnMouseButtonDown(Geo, Mouse(Lane.X(Geo, 300), 1));
		Lane.OnMouseButtonUp(Geo, Mouse(Lane.X(Geo, 300), 1));
		TestTrue(TEXT("Hero pose stays frozen while partner scrubs"), Pair.Time(0) == 800 && Pair.Time(1) == 300
			&& Lane.HeldA == 800 && Lane.HeldB < 0 && Pair.Pose.From.Equals(Frozen, .001));
		Pair.Resume();
		TestTrue(TEXT("Resync both tracks"), Pair.Time(0) == 300 && Pair.Time(1) == 300 && Lane.HeldA < 0);
		Pair.ToggleHold(1);
		const auto Partner = Pair.Pose.To.GetLocation();
		Pair.OnJump(450);
		TestTrue(TEXT("Partner can also be frozen"), Pair.Time(0) == 450 && Pair.Time(1) == 300
			&& Partner.Equals(Pair.Pose.To.GetLocation(), .001));
		Pair.Resume();
		Pair.Binding->Offset = FVector(125., 20., 2.);
		Pair.Binding->Yaw = 37.;
		Pair.Align();
		TestTrue(TEXT("Solve relative placement without editing the source"), FMath::IsNearlyEqual(Pair.Binding->Offset.X, 85., .001)
			&& FMath::IsNearlyEqual(FMath::Abs(Pair.Binding->Yaw), 180., .001) && FMath::IsNearlyEqual(Pair.Binding->Offset.Z, 2., .001));
		Pair.ResetPlacement();
		Pair.Binding->Offset.X = 190.;
		Pair.Sample(800);
		TestTrue(TEXT("Distant contact reports error"), Pair.bSampled && !Pair.Pose.bReachable && Pair.Pose.DistanceCm > 5.f);
		for (FName State : { FName(TEXT("Chase.PairUp")), FName(TEXT("Rescue.PairUp")) })
		{
			Panel->Visit(State);
			if (!TestTrue(TEXT("Both meshes retained when switching actions"), Pair.HasBodies() && Pair.Binding)) { return false; }
			Panel->Seek(Pair.Current.Markers.FindRef(TEXT("Commit")));
			TestTrue(TEXT("Finite contact samples at each commit"), Pair.Pose.From.IsValid() && Pair.Pose.To.IsValid()
				&& Pair.Pose.Weight > .99f && FMath::IsFinite(Pair.Pose.DistanceCm) && FMath::IsFinite(Pair.Pose.AngleDeg));
			AddInfo(State.ToString() + TEXT("  ") + Pair.Measurement());
		}
		Panel->Visit(TEXT("Moon.PairUp"));
		TestTrue(TEXT("Placement is per action"), Pair.Binding && Pair.Binding->Offset.X == 190. && !Panel->Document->Dirty());
		Panel->Select(NAME_None, 0);
		TestTrue(TEXT("Idle clears both pose tracks"), !Pair.HasBodies() && !Lane.PairSpec.bEnabled);
		Panel->ClosePanes();
		return !HasAnyErrors();
	}
}
#endif
