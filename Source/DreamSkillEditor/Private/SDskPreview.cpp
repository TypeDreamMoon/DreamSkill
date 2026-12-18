// Copyright DreamMoon. All Rights Reserved.

#include "SDskPreview.h"
#include "DskSlate.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetData.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/DirectionalLightComponent.h"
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
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::DreamSkill::Editor
{
	/** No ticking world, actor, gameplay animation blueprint or notify dispatch. */
	class FSkillViewportClient final : public FEditorViewportClient
	{
	public:
		using FEditorViewportClient::FEditorViewportClient;
		virtual FLinearColor GetBackgroundColor() const override { return FStyleColors::Header.GetSpecifiedColor(); }

		virtual void Draw(const FSceneView* InView, FPrimitiveDrawInterface* PDI) override
		{
			FEditorViewportClient::Draw(InView, PDI);
			if (!bFloor) { return; }
			const auto Grid = FStyleColors::Panel.GetSpecifiedColor();
			const auto Axis = FStyleColors::Secondary.GetSpecifiedColor();
			for (int32 I = -12; I <= 12; ++I)
			{
				const double V = I * 50;
				PDI->DrawLine({V, -600, 0}, {V, 600, 0}, I ? Grid : Axis, SDPG_World);
				PDI->DrawLine({-600, V, 0}, {600, V, 0}, I ? Grid : Axis, SDPG_World);
			}
			const auto Ring = FStyleColors::SelectInactive.GetSpecifiedColor();
			FVector Last(75, 0, 0);
			for (int32 I = 1; I <= 96; ++I)
			{
				const double Angle = UE_TWO_PI * I / 96;
				const FVector Next = FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0) * 75;
				PDI->DrawLine(Last, Next, Ring, SDPG_World, 0.65f, 0, true);
				Last = Next;
			}
		}

		bool bFloor = true;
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
			// Fill the unlit side of the pose without touching the level's lighting or exposure.
			Scene->DirectionalLight->SetForwardShadingPriority(1);
			auto* Fill = NewObject<UDirectionalLightComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			Fill->SetIntensity(1.05f);
			Fill->SetCastShadows(false);
			Scene->AddComponent(Fill, FTransform(FRotator(-16, -146, 0)));
			USlateThemeManager::Get().OnThemeChanged().AddSP(SharedThis(this), &SDskPreviewViewport::ThemeChanged);
		}

		void ThemeChanged(FGuid)
		{
			Client->Invalidate();
		}

		virtual void Tick(const FGeometry& Geo, double Now, float Delta) override
		{
			SEditorViewport::Tick(Geo, Now, Delta);
			const FVector2f Size = Geo.GetLocalSize();
			if (Mesh() && Size.X > 0 && Size.Y > 0 && !Size.Equals(LastSize, 1.f))
			{
				LastSize = Size;
				Frame();
			}
		}

		void Frame()
		{
			if (!Mesh()) { return; }
			// Asset binding can precede the first layout pass. Fit the height using the actual viewport aspect.
			const auto Box = Mesh()->GetBounds();
			const double Aspect = FMath::Max(1.f, LastSize.X / FMath::Max(1.f, LastSize.Y));
			const double Radius = FMath::Max(double(Box.BoxExtent.Z) * 1.32, Box.SphereRadius / Aspect);
			const double Distance = Radius * Aspect / FMath::Tan(FMath::DegreesToRadians(Client->ViewFOV * 0.5));
			Client->SetLookAtLocation(Box.Origin);
			Client->SetViewLocation(Box.Origin - Client->GetViewRotation().Vector() * Distance);
			Client->Invalidate();
		}

		void ResetView()
		{
			Client->SetViewRotation(FRotator(-9.f, 135.f, 0.f));
			Frame();
		}

		void ToggleFloor()
		{
			auto& Camera = static_cast<FSkillViewportClient&>(*Client);
			Camera.bFloor = !Camera.bFloor;
			Camera.Invalidate();
		}

		void SetBody(USkeletalMesh* Asset)
		{
			ResetClips();
			Body->SetSkeletalMesh(Asset);
			if (Asset) { ResetView(); }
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
			Result->bDrawAxes = false;
			Result->ViewFOV = 48.f;
			Result->ExposureSettings.bFixed = true;
			Result->ExposureSettings.FixedEV100 = -0.4f;
			return Result;
		}

		TSharedRef<FPreviewScene> Scene = MakeShared<FPreviewScene>(FPreviewScene::ConstructionValues()
			.SetLightRotation(FRotator(-32.f, 112.f, 0.f)).SetLightBrightness(2.55f)
			.SetCreatePhysicsScene(false).SetTransactional(false));
		USkeletalMeshComponent* Body = nullptr; // Referenced by Scene.
		TMap<FName, TStrongObjectPtr<UAnimSequence>> Clips;
		TWeakObjectPtr<UAnimSequence> Shown;
		FVector2f LastSize = FVector2f::ZeroVector;
	};

	void SDskPreview::Construct(const FArguments&)
	{
		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				Studio::Surface(FStyleColors::Header, SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 7, 0)[Studio::Label(TEXT("骨骼网格"), FStyleColors::Foreground, 9)]
				+ SHorizontalBox::Slot().FillWidth(1)
				[
					SNew(SObjectPropertyEntryBox).DisplayThumbnail(false)
					.AllowedClass(USkeletalMesh::StaticClass())
					.ObjectPath_Lambda([this] { return View && View->Mesh() ? View->Mesh()->GetPathName() : FString(); })
					.OnObjectChanged_Lambda([this](const FAssetData& Asset)
					{
						SetMesh(Cast<USkeletalMesh>(Asset.GetAsset()));
						Message = FText::GetEmpty();
					})
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12, 0, 7, 0)[Studio::Label(TEXT("动画序列"), FStyleColors::Foreground, 9)]
				+ SHorizontalBox::Slot().FillWidth(1)
				[
					SNew(SObjectPropertyEntryBox).DisplayThumbnail(false)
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
				], FMargin(10, 5))
			]
			+ SVerticalBox::Slot().FillHeight(1)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()[Studio::Surface(FStyleColors::Recessed, SAssignNew(Host, SBox))]
				+ SOverlay::Slot().VAlign(VAlign_Center).HAlign(HAlign_Center)
				[
					SNew(SVerticalBox).Visibility_Lambda([this] { return View && View->Mesh() ? EVisibility::Collapsed : EVisibility::Visible; })
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Studio::Icon("Icons.box-perspective", FStyleColors::Foreground, 32)]
					+ SVerticalBox::Slot().AutoHeight().Padding(8, 10)[Studio::Label(TEXT("选择骨骼网格，再为当前动作绑定动画序列"), FStyleColors::Foreground)]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
					[Studio::Surface(FStyleColors::SelectParent, Studio::Tool("Icons.Play", TEXT("试用 UE 模板人偶"), [this] { LoadMannequin(); }, TEXT("使用已安装模板中的 Manny 和 MM_Attack_01，不导入资产"), FStyleColors::AccentBlue), 3, true)]
				]
				+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(12, 10)
				[
					SNew(STextBlock).Font(Studio::Font(10, true)).ColorAndOpacity(FStyleColors::ForegroundHeader)
						.Visibility(EVisibility::HitTestInvisible)
						.Text_Lambda([this] { return FText::FromString(FString::Printf(TEXT("%s     %.1f%%"), *Current.ToString(), Phase * 100.f)); })
				]
				+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(8, 6)
				[
					SNew(SHorizontalBox).Visibility_Lambda([this] { return View && View->Mesh() ? EVisibility::Visible : EVisibility::Collapsed; })
					+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Visible", TEXT("网格"), [this] { View->ToggleFloor(); }, TEXT("切换地面参考线，间距 50 cm"))]
					+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Refresh", TEXT("复位"), [this] { View->ResetView(); }, TEXT("重置预览相机"))]
				]
				+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(12, 8)
				[
					SNew(STextBlock).Font(Studio::Font(9)).AutoWrapText(true).Visibility(EVisibility::HitTestInvisible)
						.ColorAndOpacity_Lambda([this] { return Message.IsEmpty() ? FStyleColors::Foreground : FStyleColors::Warning; })
						.Text_Lambda([this]
						{
							if (!Message.IsEmpty()) { return Message; }
							if (!View || !View->Mesh()) { return FText::GetEmpty(); }
							return View->Clip(Current) ? INVTEXT("姿态预览") : INVTEXT("当前动作未绑定序列");
						})
				]
			]
		];
	}

	void SDskPreview::SetMesh(USkeletalMesh* Asset)
	{
		if (!View && Asset) { Host->SetContent(SAssignNew(View, SDskPreviewViewport)); }
		if (View) { View->SetBody(Asset); }
	}


	void SDskPreview::Sample(FName Action, int32 AtMs, int32 DurationMs)
	{
		Current = Action;
		Phase = DurationMs > 0 ? FMath::Clamp(float(AtMs) / DurationMs, 0.f, 1.f) : 0.f;
		if (View) { View->Pose(Current, Phase); }
	}

	bool SDskPreview::LoadMannequin()
	{
		const FString Root = TEXT("/Game/Characters/");
		const FString Template = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
		const FString BodyPath = Root + TEXT("Mannequins/Meshes/SKM_Manny_Simple");
		const FString PosePath = Root + TEXT("Mannequins/Anims/Unarmed/Attack/MM_Attack_01");
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters"))
			&& FPaths::FileExists(Template / TEXT("Mannequins/Meshes/SKM_Manny_Simple.uasset")))
		{
			Mount = FPackageName::RegisterMountPoint(Root, Template);
		}
		ON_SCOPE_EXIT { if (Mount) { FPackageName::UnRegisterMountPoint(Mount); } };
		Message = INVTEXT("未找到兼容的 Manny 模板资源，请从项目选择网格和序列。");
		if (!FPackageName::DoesPackageExist(BodyPath) || !FPackageName::DoesPackageExist(PosePath)) { return false; }
		auto* Mesh = LoadObject<USkeletalMesh>(nullptr, *(BodyPath + TEXT(".SKM_Manny_Simple")));
		auto* Sequence = LoadObject<UAnimSequence>(nullptr, *(PosePath + TEXT(".MM_Attack_01")));
		if (!Mesh || !Sequence || !Mesh->GetSkeleton() || Mesh->GetSkeleton() != Sequence->GetSkeleton()) { return false; }
		SetMesh(Mesh);
		if (!View->Bind(Current, Sequence)) { return false; }
		View->Pose(Current, Phase);
		Message = FText::GetEmpty();
		return true;
	}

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
