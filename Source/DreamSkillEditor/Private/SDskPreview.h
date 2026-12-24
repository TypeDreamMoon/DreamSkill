// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillAnimPlan.h"
#include "DreamSkillViewer.h"
#include "DreamSkillSpacePlayer.h"
#include "DskShapeEditor.h"
#include "DskCameraPreview.h"
#include "DskPreviewProfile.h"
#include "DskSparring.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SScrollBox;
class USkeletalMesh;
class UAnimSequence;
class UStaticMesh;
class UStaticMeshComponent;

namespace UE::DreamSkill::Editor
{
	struct FDskTemplateAssets;
	namespace Templates { struct FPreview; }
	class SDskPreviewViewport;
	class SDskRigViewport;
	class FDskRigViewport;
	namespace Tests { class FStarfallPreview; class FRigViewportTest; class FStarfallSpace; class FCourtFraming; }

	class SDskPreview final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskPreview) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&);
		void Configure(const FWorkspace& Document, FName State);
		void Sample(int32 AtMs);
		void FollowCamera(bool Enable);
		void SetViewPolicy(EDreamSkillViewPolicy Choice);
		EDreamSkillViewPolicy ViewPolicy() const { return Policy; }
		FDreamSkillSpaceSample SpaceSample(int32 AtMs) const;
		void SetSpaceReady(bool bReady);
		void SkipLocalView(bool bSkip);
		TFunction<void()> OnPolicyChanged;
		const FDreamSkillViewSample& ViewerSample() const { return LocalView; }
		TSharedRef<SWidget> ViewInspector(TFunction<void(int32)> Jump, TFunction<void()> Edit);
		float ViewAngle() const;
		TFunction<void(FName, int32)> OnRigPick;
		TFunction<void(FName, FVector)> OnRigMove;
		void SelectRigKey(FName Id);
		FName RigKey() const;
		FString RigFingerprint() const;
		bool RigFrame(FMinimalViewInfo& Out, int32& SampleMs) const;
		bool RigBasis(FTransform& Anchor, FTransform& Target) const;
		bool RigVisible() const;
		bool RigDrawn() const;
		int32 RigPointCount() const;
		const FDskCameraPreview& Shots() const { return StageCamera; }
		void ClearBindings();
		bool SaveProfile(FString& Error);
		bool RestoreProfile(FString& Error);
		bool InheritProfile(const FString& File, bool bKeepCurrent, FString& Error);
		bool CreateSharedProfile(const FString& Id, FString& Error);
		const FDskPreviewProfile& PreviewProfile() const { return Profile; }
		UPoseableMeshComponent* PreviewBody() const;
		bool ShowingReferencePose() const { return bReferencePose; }
		UStaticMeshComponent* PreviewWeapon() const;
		void ConfigureTemplate(const Templates::FPreview& Draft);
		bool CaptureTemplateAssets(FDskTemplateAssets& Out, FString& Error) const;
		bool ApplyTemplateAssets(const FDskTemplateAssets& Assets, FString& Error);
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
		friend class SDskDiagnostics;
		friend class FWorkspaceCapture;
		friend class Tests::FStarfallPreview;
		friend class Tests::FStarfallSpace;
		friend class Tests::FRigViewportTest;
		friend class Tests::FCourtFraming;
		friend class SDskPreviewViewport;
		TSharedRef<SWidget> RigOverlay();
		float InsetWidth() const;
		TSharedRef<SWidget> ViewerBar();
		TSharedRef<SWidget> SpaceInspector();
		FString SpaceStatus() const;
		void ApplyViewer();
		float ViewEV() const;
		bool ViewerCamera() const;
		void SetMesh(USkeletalMesh* Mesh, bool bSample = true);
		void FrontView();
		TStrongObjectPtr<UAnimSequence> ReferencePose;
		bool bReferencePose = false;
		void RebuildBindings();
		TSharedRef<SWidget> ProfileControls();
		TSharedRef<SWidget> SharedProfileControls();
		TSharedRef<SWidget> SharedProfileMenu();
		bool ApplyProfile(FDskPreviewProfile Next, FString& Error);
		bool SnapshotProfile(FDskPreviewProfile& Next, FString& Error) const;
		bool ResetResource(FName Key, FGuid Id, FString& Error);
		void SetWeapon(UStaticMesh* Asset, bool bSample = true);
		FName PreviewSetId;
		FDskPreviewProfile Profile;
		FString ProfileEntry, ProfileRevision;
		FText ProfileStatus;
		FName PrimaryKey() const;
		FName ResourceKey(const FDreamSkillClip& Clip) const;
		UObject* Bound(FName Key) const;
		void SetResource(FName Key, UObject* Asset);
		TSharedPtr<SDskPreviewViewport> View;
		TSharedPtr<FDskRigViewport> Rig;
		TSharedPtr<SDskRigViewport> Inset;
		TSharedPtr<SBox> InsetHost;
		bool bFitRig = false;
		TSharedPtr<SBox> Host;
		TSharedPtr<SScrollBox> BindingRows;
		TMap<FName, TStrongObjectPtr<UObject>> Resources;
		FDreamSkillAction Action;
		FDreamSkillAnimPlanData Plan;
		FDskCameraPreview StageCamera;
		EDreamSkillViewPolicy Policy = EDreamSkillViewPolicy::Authored;
		FDreamSkillViewSample LocalView{};
		bool bSpaceReady = true;
		int32 SkipMs = INDEX_NONE;
		bool bFollowCamera = false;
		FName Current;
		int32 TimeMs = 0, LayerCount = 0;
		float Phase = 0.f;
		FString PlanError, PoseError;
		FText Message;
	};
}
