// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillDefinition.h"

class FPrimitiveDrawInterface;
class SWidget;
class USkinnedMeshComponent;

namespace UE::DreamSkill::Editor
{
	class FWorkspace;

	struct FShapePose
	{
		FTransform Frame = FTransform::Identity;
		double HalfHeight = 0.;
	};

	/** One inspector gesture. Only Apply mutates a source buffer. */
	struct FShapeDraft
	{
		FDreamSkillHitDefinition Hit;
		FName Slot;
		FString Anchor, Tip;
		FString File, Source, Fingerprint;
		int32 Uses = 0;
		bool bReadOnly = true;

		bool ScaleFrom(const FDreamSkillHitDefinition& Initial, double DeltaPixels);
		bool Resolve(TFunctionRef<bool(FName, FTransform&)> Lookup, FShapePose& Pose, FString& Error) const;
		bool Apply(FWorkspace& Document, FString& Error) const;
	};

	namespace Shapes
	{
		bool OnMesh(const FShapeDraft& Draft, const USkinnedMeshComponent* Body, FShapePose& Pose, FString& Error);
	}

	class FShapeEditor
	{
	public:
		void Select(const FWorkspace& Document, FGuid Id);
		TSharedRef<SWidget> Controls(TSharedRef<FWorkspace> Document, TFunction<void(FString)> Completed, TFunction<void()> Redraw);
		void Draw(FPrimitiveDrawInterface* PDI, const USkinnedMeshComponent* Body) const;
		FString Hint(const USkinnedMeshComponent* Body) const;
		TSharedPtr<FShapeDraft> Selection() const { return Current; }

	private:
		TSharedPtr<FShapeDraft> Current;
	};
}
