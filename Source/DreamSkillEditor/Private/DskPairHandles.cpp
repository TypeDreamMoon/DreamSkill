// Copyright DreamMoon. All Rights Reserved.

#include "DskPairHandles.h"
#include "SceneView.h"

namespace UE::DreamSkill::Editor
{
	void FDskPairHandles::Project(const FIntRect& Bounds, const FIntRect& ViewRect, const FMatrix& Matrix, FVector Center, FVector Tip)
	{
		Rect = ViewRect - Bounds.Min;
		Size = FVector2D(Bounds.Width(), Bounds.Height());
		Pivot = Center;
		bVisible = Rect.Width() > 0 && Rect.Height() > 0
			&& FSceneView::ProjectWorldToScreen(Center, Rect, Matrix, Foot)
			&& FSceneView::ProjectWorldToScreen(Tip, Rect, Matrix, Arrow);
		if (bVisible) { ClipToWorld = Matrix.Inverse(); }
	}

	bool FDskPairHandles::Ground(FVector2D Pixel, FVector& Out) const
	{
		if (!bVisible) { return false; }
		FVector Origin, Ray;
		FSceneView::DeprojectScreenToWorld(Pixel, Rect, ClipToWorld, Origin, Ray);
		if (FMath::Abs(Ray.Z) < .001) { return false; }
		const double T = (Pivot.Z - Origin.Z) / Ray.Z;
		if (T <= 0.) { return false; }
		Out = Origin + Ray * T;
		return !Out.ContainsNaN();
	}

	bool FDskPairDrag::Begin(const FDskPairHandles& View, FVector2D Point, FVector Placement, double Angle)
	{
		const double A = (Point - View.Foot).SizeSquared(), B = (Point - View.Arrow).SizeSquared();
		if (FMath::Min(A, B) > 121. || !View.Ground(Point, Grab)) { return false; }
		Handles = View;
		Offset = Placement;
		Yaw = Angle;
		bRotate = B < A;
		return true;
	}

	bool FDskPairDrag::Update(FVector2D Point, FVector& Placement, double& Angle) const
	{
		FVector Cursor;
		if (!Handles.Ground(Point, Cursor)) { return false; }
		if (bRotate)
		{
			if ((Cursor - Handles.Pivot).Size2D() < 1.) { return false; }
			Angle = FRotator::NormalizeAxis(Yaw + (Cursor - Handles.Pivot).Rotation().Yaw - (Grab - Handles.Pivot).Rotation().Yaw);
			return true;
		}

		// During a pull the displayed pivot is already displaced toward the hero.
		// Invert that radial displacement before updating the authored contact placement.
		const FVector Goal = Handles.Pivot + Cursor - Grab;
		const double Sign = (Handles.Pivot.GetSafeNormal2D() | Offset.GetSafeNormal2D()) < 0. ? -1. : 1.;
		const double Radius = Offset.Size2D() + Sign * (Goal.Size2D() - Handles.Pivot.Size2D());
		if (Goal.Size2D() < 1. || Radius < 1. || Radius > 5000.) { return false; }
		Placement = Goal.GetSafeNormal2D() * (Sign * Radius);
		Placement.Z = Offset.Z;
		return true;
	}
}
