// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillAnimPlan.h"
#include "DskShapeEditor.h"
#include "DskCameraPreview.h"
#include "DskSparring.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SScrollBox;
class USkeletalMesh;
class UAnimSequence;

namespace UE::DreamSkill::Editor
{
	class SDskPreviewViewport;

	class SDskPreview final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskPreview) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&);
		void Configure(const FWorkspace& Document, FName State);
		void Sample(int32 AtMs);
		void FollowCamera(bool Enable);
		float ViewAngle() const;
		const FDskCameraPreview& Shots() const { return StageCamera; }
		void ClearBindings();
		bool LoadMannequin();
		TSharedRef<SWidget> BindingPanel();
		TSharedRef<SWidget> SparringPanel();
		void UpdatePartners(int32 Count, bool Arrange = false, bool Reframe = true);
		TFunction<void()> ShowPartners;
		TSharedRef<FDskSparring> Arena = MakeShared<FDskSparring>();
		void InvalidateShape();
		bool BindAsset(FGuid Id, UObject* Asset, FString& Error);
		bool CanBind(UObject* Asset, FString& Error) const;
		int32 ActiveEffects() const;
		TSharedRef<FShapeEditor> Shapes = MakeShared<FShapeEditor>();

	private:
		friend class FWorkspaceCapture;
		void SetMesh(USkeletalMesh* Mesh);
		void RebuildBindings();
		FName PrimaryKey() const;
		FName ResourceKey(const FDreamSkillClip& Clip) const;
		UObject* Bound(FName Key) const;
		void SetResource(FName Key, UObject* Asset);
		TSharedPtr<SDskPreviewViewport> View;
		TSharedPtr<SBox> Host;
		TSharedPtr<SScrollBox> BindingRows;
		TMap<FName, TStrongObjectPtr<UObject>> Resources;
		FDreamSkillAction Action;
		FDreamSkillAnimPlanData Plan;
		FDskCameraPreview StageCamera;
		bool bFollowCamera = false;
		FName Current;
		int32 TimeMs = 0, LayerCount = 0;
		float Phase = 0.f;
		FString PlanError, PoseError;
		FText Message;
	};
}
