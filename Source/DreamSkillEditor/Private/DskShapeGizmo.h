// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FPrimitiveDrawInterface;
class FSceneView;
class USkinnedMeshComponent;
struct FGeometry;
struct FPointerEvent;

namespace UE::DreamSkill::Editor
{
	class FShapeEditor;
	struct FShapeDraft;
	struct FShapePose;
	namespace Tests { class FShapeHandleTest; }

	/** One instance per preview client. A drag changes only the pending inspector values. */
	class FShapeGizmo
	{
	public:
		void Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI, const USkinnedMeshComponent* Body,
			const TSharedPtr<FShapeEditor>& Editor);
		bool Begin(const FGeometry& Geo, const FPointerEvent& Event);
		bool Active() const { return Drag.IsValid(); }
		void Move(const FGeometry& Geo, const FPointerEvent& Event);
		void End(bool bCancel);

	private:
		friend class Tests::FShapeHandleTest;
		enum class EField : uint8 { X, Y, Z, Radius, HalfHeight };
		struct FHandle
		{
			EField Field = EField::X;
			FVector Axis = FVector::ZeroVector;
			FVector Position = FVector::ZeroVector;
			FVector2D Pixel = FVector2D::ZeroVector;
			FVector2D PixelsPerCm = FVector2D::ZeroVector;
			double DepthRate = 0.;
			double Initial = 0.;
		};

		void Project(const FShapeDraft& Draft, const FShapePose& Pose, const FMatrix& WorldToClip, const FIntRect& Rect);
		bool BeginAt(const TSharedPtr<FShapeDraft>& Draft, FVector2D Pixel, double Tolerance);
		void MoveTo(FVector2D Pixel);
		void SetValue(double Value);

		TArray<FHandle, TInlineAllocator<3>> Handles;
		TWeakPtr<FShapeEditor> Owner;
		TWeakPtr<FShapeDraft> Shown;
		FVector2D ViewSize = FVector2D::ZeroVector;
		TSharedPtr<FShapeDraft> Drag;
		FVector2D Grab = FVector2D::ZeroVector;
		FHandle Selected;
	};
}
