// Copyright DreamMoon. All Rights Reserved.

#include "SDskPreview.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetData.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "PreviewScene.h"
#include "PropertyCustomizationHelpers.h"
#include "SEditorViewport.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::DreamSkill::Editor
{
	/** No ticking world, actor, gameplay animation blueprint or notify dispatch. */
	class SDskPreviewViewport final : public SEditorViewport
	{
	public:
		SLATE_BEGIN_ARGS(SDskPreviewViewport) {}
		SLATE_END_ARGS()

		void Construct(const FArguments&)
		{
			SEditorViewport::Construct(SEditorViewport::FArguments());
			Body = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Body->SetDisablePostProcessBlueprint(true);
			Body->SetAnimationMode(EAnimationMode::AnimationSingleNode);
			Scene->AddComponent(Body, FTransform::Identity);
		}

		void SetBody(USkeletalMesh* Asset)
		{
			ResetClips();
			Body->SetSkeletalMesh(Asset);
			if (Asset)
			{
				Client->SetViewRotation(FRotator(-8.f, 135.f, 0.f));
				Client->FocusViewportOnBox(Asset->GetBounds().GetBox(), true);
			}
			Client->Invalidate();
		}

		USkeletalMesh* Mesh() const { return Body->GetSkeletalMeshAsset(); }
		UAnimSequence* Clip(FName State) const
		{
			const auto* Found = Clips.Find(State);
			return Found ? Found->Get() : nullptr;
		}

		void ResetClips()
		{
			Clips.Reset();
			Body->SetAnimation(nullptr);
			Shown.Reset();
			Client->Invalidate();
		}

		bool Bind(FName State, UAnimSequence* Asset)
		{
			if (Asset && (!Mesh() || !Mesh()->GetSkeleton() || Asset->GetSkeleton() != Mesh()->GetSkeleton())) { return false; }
			if (Asset) { Clips.Add(State, TStrongObjectPtr<UAnimSequence>(Asset)); }
			else { Clips.Remove(State); }
			return true;
		}

		void Pose(FName State, float Phase)
		{
			if (!Mesh()) { return; }
			UAnimSequence* Sequence = Clip(State);
			if (Sequence != Shown.Get())
			{
				Body->SetAnimation(Sequence);
				Shown = Sequence;
			}
			if (Sequence) { Body->SetPosition(Phase * Sequence->GetPlayLength(), false); }
			Body->TickAnimation(0.f, false);
			Body->RefreshBoneTransforms();
			Body->UpdateBounds();
			Body->MarkRenderDynamicDataDirty();
			Client->Invalidate();
		}

	private:
		virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override
		{
			// SceneViewport can keep the client alive after this widget releases its own reference.
			TSharedRef<FEditorViewportClient> Result = MakeShareable(
				new FEditorViewportClient(nullptr, &Scene.Get(), SharedThis(this)),
				[KeepAlive = Scene](FEditorViewportClient* Old) { delete Old; });
			Result->SetViewMode(VMI_Lit);
			Result->SetRealtime(false);
			return Result;
		}

		TSharedRef<FPreviewScene> Scene = MakeShared<FPreviewScene>(FPreviewScene::ConstructionValues().SetCreatePhysicsScene(false).SetTransactional(false));
		USkeletalMeshComponent* Body = nullptr; // Referenced by Scene.
		TMap<FName, TStrongObjectPtr<UAnimSequence>> Clips;
		TWeakObjectPtr<UAnimSequence> Shown;
	};

	void SDskPreview::Construct(const FArguments&)
	{
		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(USkeletalMesh::StaticClass())
				.ObjectPath_Lambda([this] { return View && View->Mesh() ? View->Mesh()->GetPathName() : FString(); })
				.OnObjectChanged_Lambda([this](const FAssetData& Asset)
				{
					if (!View) { Host->SetContent(SAssignNew(View, SDskPreviewViewport)); }
					View->SetBody(Cast<USkeletalMesh>(Asset.GetAsset()));
					Message = FText::GetEmpty();
				})
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(UAnimSequence::StaticClass())
				.IsEnabled_Lambda([this] { return View && View->Mesh() && !Current.IsNone(); })
				.ObjectPath_Lambda([this]
				{
					const auto* Asset = View ? View->Clip(Current) : nullptr;
					return Asset ? Asset->GetPathName() : FString();
				})
				.OnObjectChanged_Lambda([this](const FAssetData& Asset)
				{
					if (!View || !View->Bind(Current, Cast<UAnimSequence>(Asset.GetAsset())))
					{
						Message = NSLOCTEXT("DreamSkill", "SkeletonMismatch", "Choose a sequence using the selected mesh skeleton.");
						return;
					}
					Message = FText::GetEmpty();
					View->Pose(Current, Phase);
				})
			]
			+ SVerticalBox::Slot().FillHeight(1)
			[
				SAssignNew(Host, SBox)
				[
					SNew(STextBlock).AutoWrapText(true).Text(NSLOCTEXT("DreamSkill", "PickMesh",
						"Select a skeletal mesh, then bind one sequence per action. Preview follows normalized action time."))
				]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]
				{
					return Message.IsEmpty() ? FText::FromString(FString::Printf(TEXT("%s   %.1f%%   /   Pose only"),
						*Current.ToString(), Phase * 100.f)) : Message;
				})
			]
		];
	}

	void SDskPreview::Sample(FName Action, int32 AtMs, int32 DurationMs)
	{
		Current = Action;
		Phase = DurationMs > 0 ? FMath::Clamp(float(AtMs) / DurationMs, 0.f, 1.f) : 0.f;
		if (View) { View->Pose(Current, Phase); }
	}

	void SDskPreview::ClearBindings()
	{
		if (View) { View->ResetClips(); }
		Message = FText::GetEmpty();
	}
}
