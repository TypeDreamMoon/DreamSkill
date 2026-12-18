// Copyright DreamMoon. All Rights Reserved.

#include "DskShapeGizmo.h"
#include "DskShapeEditor.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShapeHandleTest, "DreamSkill.Editor.Workspace.ShapeGizmo",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FShapeHandleTest::RunTest(const FString& Parameters)
	{
		using EField = FShapeGizmo::EField;
		// A perspective camera looking down +Z, with the origin of a 1000 x 800 view offset.
		const FMatrix Projection(FPlane(1., 0., 0., 0.), FPlane(0., 1., 0., 0.),
			FPlane(0., 0., 0., 1.), FPlane(0., 0., 1., 0.));
		const FIntRect Rect(20, 10, 1020, 810);
		auto ProjectPixel = [](FVector Point)
		{
			return FVector2D(520. + 500. * Point.X / Point.Z, 410. - 400. * Point.Y / Point.Z);
		};
		const FVector Center(0., 0., 200.);
		FShapePose Pose;
		Pose.Frame = FTransform(FRotator(30., 25., 35.), Center);
		FShapeGizmo Gizmo;
		auto Draft = MakeShared<FShapeDraft>();
		Gizmo.Shown = Draft;
		auto& Hit = Draft->Hit;
		Hit.Shape = EDreamSkillHitShape::Box;
		const FVector Start(31., 24., 42.);
		Hit.HalfExtentCm = Start;
		Gizmo.Project(*Draft, Pose, Projection, Rect);
		TestTrue(TEXT("No handles on templates"), Gizmo.Handles.IsEmpty());
		Draft->bReadOnly = false;
		Gizmo.Project(*Draft, Pose, Projection, Rect);
		if (!TestEqual(TEXT("Box has three independent handles"), Gizmo.Handles.Num(), 3)) { return false; }
		TestFalse(TEXT("Empty space belongs to camera controls"), Gizmo.BeginAt(Draft, FVector2D::ZeroVector, 10.));
		TestFalse(TEXT("Stale projection ignored"), Gizmo.BeginAt(MakeShared<FShapeDraft>(*Draft), Gizmo.Handles[0].Pixel, 10.));

		auto Drag = [&](EField Field, double Change)
		{
			const auto* Handle = Gizmo.Handles.FindByPredicate([Field](const auto& H) { return H.Field == Field; });
			if (!Handle) { AddError(TEXT("Missing handle")); return false; }
			TestTrue(TEXT("Hit test matches the drawn point"), Handle->Pixel.Equals(ProjectPixel(Handle->Position), .001));
			const FVector2D Pointer = Handle->Pixel + FVector2D(1., -2.);
			if (!TestTrue(TEXT("Grab near projected tip"), Gizmo.BeginAt(Draft, Pointer, 10.))) { return false; }
			const FVector Tip = Center + Handle->Initial * Handle->Axis;
			const FVector2D Delta = ProjectPixel(Tip + Change * Handle->Axis) - ProjectPixel(Tip);
			Gizmo.MoveTo(Pointer + Delta * .5);
			Gizmo.MoveTo(Pointer + Delta);
			return true;
		};
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (!Drag(static_cast<EField>(Index), 23.)) { return false; }
			FVector Expected = Start;
			Expected[Index] += 23.;
			TestTrue(TEXT("Perspective drag changes just one half extent"), Hit.HalfExtentCm.Equals(Expected, .001));
			Gizmo.End(true);
			TestTrue(TEXT("Cancel restores starting dimension"), Hit.HalfExtentCm == Start && !Gizmo.Active());
		}

		Hit.Shape = EDreamSkillHitShape::Capsule;
		Hit.RadiusCm = 10.f;
		Hit.HalfHeightCm = 24.f;
		Gizmo.Project(*Draft, Pose, Projection, Rect);
		if (!Drag(EField::HalfHeight, -20.)) { return false; }
		TestEqual(TEXT("Cannot shrink below end caps"), Hit.HalfHeightCm, 10.f);
		Gizmo.End(true);
		if (!Drag(EField::Radius, 25.)) { return false; }
		TestEqual(TEXT("Radius bounded by half height"), Hit.RadiusCm, 24.f);
		Gizmo.End(true);

		for (auto Type : { EDreamSkillHitShape::Sphere, EDreamSkillHitShape::SocketSweep })
		{
			Hit.Shape = Type;
			Hit.RadiusCm = 12.f;
			Gizmo.Project(*Draft, Pose, Projection, Rect);
			TestEqual(TEXT("Radius only"), Gizmo.Handles.Num(), 1);
			if (!Drag(EField::Radius, 8.)) { return false; }
			Gizmo.End(false);
			TestEqual(TEXT("Release keeps pending radius"), Hit.RadiusCm, 20.f);
		}
		Pose.Frame.SetLocation(-Center);
		Gizmo.Project(*Draft, Pose, Projection, Rect);
		TestTrue(TEXT("Do not grab through camera"), Gizmo.Handles.IsEmpty());
		return !HasAnyErrors();
	}
}
#endif
