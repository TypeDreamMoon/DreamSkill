// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Camera/CameraTypes.h"
#include "DreamSkillCameraRig.h"

class FSceneView;
class FPrimitiveDrawInterface;
class USkinnedMeshComponent;
struct FDreamSkillAction;
struct FGeometry;
struct FPointerEvent;

namespace UE::DreamSkill::Editor
{
	namespace Tests { class FRigViewportTest; }
	class FDskCameraPreview;

	/** The guide is the smooth, unshaken path. The camera and final image use the full sample. */
	class FDskRigViewport
	{
	public:
		void Configure(const FDreamSkillAction& Action, FString Fingerprint);
		bool Sample(const USkinnedMeshComponent* Body, const USkinnedMeshComponent* Partner, int32 TimeMs,
			const FDskCameraPreview* Frames = nullptr);
		void Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI);
		bool Begin(const FGeometry& Geo, const FPointerEvent& Event, int32& TimeMs);
		bool Move(const FGeometry& Geo, const FPointerEvent& Event);
		bool End(bool bCancel, FVector& Position);
		bool Dragging() const { return Rig.Keys.IsValidIndex(DragIndex); }
		bool Enabled() const { return Rig.bEnabled; }
		int32 Count() const { return Points.Num(); }
		void Select(FName Id);
		bool Basis(FTransform& OutAnchor, FTransform& OutTarget) const;
		void Fit(double Aspect, FMinimalViewInfo& Out) const;

		FMinimalViewInfo Lens;
		FName Selected;
		FString Revision, Error;
		int32 SampleMs = INDEX_NONE;
		bool bFree = true;

	private:
		friend class Tests::FRigViewportTest;
		bool Resolve(const USkinnedMeshComponent* Body, const USkinnedMeshComponent* Partner, FName Role,
			FTransform& Out, const FDskCameraPreview* Frames);
		void BuildPath();
		bool Unproject(FVector2D Pixel, const FVector& Center, FVector& World) const;
		bool GrabPoint(FVector2D Pixel, int32& TimeMs);
		bool DragTo(FVector2D Pixel);

		FDreamSkillCameraRig Rig;
		TMap<FName, FName> Roles;
		FTransform Anchor = FTransform::Identity, Target = FTransform::Identity;
		TArray<FVector> Path, Points;
		TSet<int32> Cuts;
		struct FHit { FVector2D Pixel; int32 Index; };
		TArray<FHit> Hits;
		FIntRect Rect = FIntRect(0, 0, 0, 0);
		FVector2D ViewSize = FVector2D::ZeroVector;
		FMatrix Inverse = FMatrix::Identity;
		FVector Normal = FVector::ZeroVector;
		int32 DragIndex = INDEX_NONE;
		FVector Grab = FVector::ZeroVector, Original = FVector::ZeroVector, Origin = FVector::ZeroVector;
	};
}
