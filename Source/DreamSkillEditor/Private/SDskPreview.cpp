// Copyright DreamMoon. All Rights Reserved.

#include "SDskPreview.h"
#include "DskSlate.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetData.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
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
	class FSkillViewportClient final : public FEditorViewportClient
	{
	public:
		using FEditorViewportClient::FEditorViewportClient;
		virtual FLinearColor GetBackgroundColor() const override { return FStyleColors::Recessed.GetSpecifiedColor(); }
	};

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
		friend class FDskPreviewSample;
		virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override
		{
			// SceneViewport can keep the client alive after this widget releases its own reference.
			TSharedRef<FEditorViewportClient> Result = MakeShareable(
				new FSkillViewportClient(nullptr, &Scene.Get(), SharedThis(this)),
				[KeepAlive = Scene](FEditorViewportClient* Old) { delete Old; });
			Result->SetViewMode(VMI_Lit);
			Result->SetRealtime(false);
			return Result;
		}

		TSharedRef<FPreviewScene> Scene = MakeShared<FPreviewScene>(FPreviewScene::ConstructionValues()
			.SetLightRotation(FRotator(-32.f, 112.f, 0.f)).SetLightBrightness(2.15f)
			.SetCreatePhysicsScene(false).SetTransactional(false));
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

	#if WITH_DEV_AUTOMATION_TESTS
	bool SDskPreview::BindPreview(USkeletalMesh* Mesh, UAnimSequence* Sequence)
	{
		if (!View) { Host->SetContent(SAssignNew(View, SDskPreviewViewport)); }
		View->SetBody(Mesh);
		if (!View->Bind(Current, Sequence)) { return false; }
		View->Pose(Current, Phase);
		return true;
	}
#endif

	void SDskPreview::ClearBindings()
	{
		if (View) { View->ResetClips(); }
		Message = FText::GetEmpty();
	}
#if WITH_DEV_AUTOMATION_TESTS
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskPreviewSample, "DreamSkill.Editor.Workspace.SkeletalPreview",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDskPreviewSample::RunTest(const FString& Parameters)
	{
		// Reuse the template's compatible mesh and animation without importing or modifying project assets.
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		const FString Root = TEXT("/Game/Characters/");
		if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
		{
			const FString Content = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
			if (!TestTrue(TEXT("UE template installed"), FPaths::FileExists(Content / TEXT("Mannequins/Anims/Unarmed/MM_Idle.uasset"))
				&& FPaths::FileExists(Content / TEXT("Mannequins/Meshes/SKM_Manny_Simple.uasset")))) { return false; }
			Mount = FPackageName::RegisterMountPoint(Root, Content);
			if (!TestTrue(TEXT("Temporary template mount"), Mount.IsValid())) { return false; }
		}
		ON_SCOPE_EXIT { if (Mount.IsValid()) { FPackageName::UnRegisterMountPoint(Mount); } };
		auto* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
		auto* Sequence = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle"));
		if (!TestTrue(TEXT("Template mannequin and idle"), Mesh && Sequence && Mesh->GetSkeleton() &&
			Sequence->GetSkeleton() == Mesh->GetSkeleton() && Sequence->GetPlayLength() > 0.f)) { return false; }
		const bool bMeshDirty = Mesh->GetPackage()->IsDirty();
		const bool bSequenceDirty = Sequence->GetPackage()->IsDirty();
		const auto Viewport = SNew(SDskPreviewViewport);
		Viewport->SetBody(Mesh);
		const auto* Body = Viewport->Body;
		if (!TestTrue(TEXT("Preview world only"), Body->IsRegistered() && Body->GetWorld() && Body->GetWorld()->WorldType == EWorldType::EditorPreview
			&& !Body->GetOwner() && Viewport->Bind(TEXT("Sword.A1"), Sequence))) { return false; }
		Viewport->Pose(TEXT("Sword.A1"), 0.75f);
		TestEqual(TEXT("Sample sequence"), Body->GetPosition(), Sequence->GetPlayLength() * 0.75f, 0.00001f);
		Viewport->Pose(TEXT("Sword.A1"), 0.25f);
		TestEqual(TEXT("Scrub backwards"), Body->GetPosition(), Sequence->GetPlayLength() * 0.25f, 0.00001f);
		TestFalse(TEXT("Sampling leaves player stopped"), Body->IsPlaying());
		Viewport->ResetClips();
		TestNull(TEXT("Clear action binding"), Viewport->Clip(TEXT("Sword.A1")));
		TestTrue(TEXT("Source packages unchanged"), Mesh->GetPackage()->IsDirty() == bMeshDirty && Sequence->GetPackage()->IsDirty() == bSequenceDirty);
		return !HasAnyErrors();
	}
#endif
}
