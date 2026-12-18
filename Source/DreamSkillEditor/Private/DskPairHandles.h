// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Editor
{
	/** Screen coordinates of the partner's foot and facing arrow, in viewport pixels. */
	struct FDskPairHandles
	{
		FIntRect Rect = FIntRect(0, 0, 0, 0);
		FMatrix ClipToWorld = FMatrix::Identity;
		FVector2D Size = FVector2D::ZeroVector, Foot = FVector2D::ZeroVector, Arrow = FVector2D::ZeroVector;
		FVector Pivot = FVector::ZeroVector;
		bool bVisible = false;

		void Project(const FIntRect& Bounds, const FIntRect& ViewRect, const FMatrix& Matrix, FVector Center, FVector Tip);
		bool Ground(FVector2D Pixel, FVector& Out) const;
	};

	struct FDskPairDrag
	{
		FDskPairHandles Handles;
		FVector Grab = FVector::ZeroVector, Offset = FVector::ZeroVector;
		double Yaw = 0.;
		bool bRotate = false;

		bool Begin(const FDskPairHandles& View, FVector2D Point, FVector Placement, double Angle);
		bool Update(FVector2D Point, FVector& Placement, double& Angle) const;
	};
}
