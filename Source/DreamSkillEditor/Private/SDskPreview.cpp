// Copyright DreamMoon. All Rights Reserved.

#include "SDskPreview.h"
#include "DreamSkillScenePreview.h"
#include "SDskTemplateWizard.h"
#include "DskSlate.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetData.h"
#include "DskEffectPreview.h"
#include "DskPoseLayers.h"
#include "DskShapeGizmo.h"
#include "DskRigViewport.h"
#include "SDskRigViewport.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "SDskTimeline.h"
#include "Layout/ArrangedChildren.h"
#endif
#include "DskWorkspace.h"
#include "NiagaraSystem.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Interfaces/IPluginManager.h"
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
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::DreamSkill::Editor
{
	/** No ticking world, actor, gameplay animation blueprint or notify dispatch. */
	class FSkillViewportClient final : public FDskLensClient
	{
	public:
		using FDskLensClient::FDskLensClient;

		virtual void Draw(const FSceneView* InView, FPrimitiveDrawInterface* PDI) override
		{
			FEditorViewportClient::Draw(InView, PDI);
			if (Rig) { Rig->Draw(InView, PDI); }
			if (Shapes) { Shapes->Draw(PDI, Target.Get()); }
			Gizmo.Draw(InView, PDI, Target.Get(), Shapes);
			if (Arena) { Arena->Draw(PDI); }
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

		FShapeGizmo Gizmo;
		TSharedPtr<FDskRigViewport> Rig;
		TSharedPtr<FDskSparring> Arena;
		bool bFloor = true;
		TSharedPtr<FShapeEditor> Shapes;
		TWeakObjectPtr<UPoseableMeshComponent> Target;
	};

	class SDskPreviewViewport final : public SEditorViewport
	{
	public:
		SLATE_BEGIN_ARGS(SDskPreviewViewport) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& Args, TSharedPtr<FShapeEditor> Shapes = nullptr, TSharedPtr<FDskSparring> Partners = nullptr)
		{
			SEditorViewport::Construct(SEditorViewport::FArguments());
			Body = NewObject<UPoseableMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			auto& Camera = static_cast<FSkillViewportClient&>(*Client);
			Camera.Shapes = Shapes;
			Arena = Partners;
			Camera.Arena = Arena;
			Camera.Target = Body;
			Scene->AddComponent(Body, FTransform::Identity);
			// Fill the unlit side of the pose without touching the level's lighting or exposure.
			Scene->DirectionalLight->SetForwardShadingPriority(1);
			Fill = NewObject<UDirectionalLightComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			Fill->SetIntensity(1.05f);
			Fill->SetCastShadows(false);
			Scene->AddComponent(Fill, FTransform(FRotator(-16, -146, 0)));
			USlateThemeManager::Get().OnThemeChanged().AddSP(SharedThis(this), &SDskPreviewViewport::ThemeChanged);
		}

		FShapeGizmo& Handles() const { return static_cast<FSkillViewportClient&>(*Client).Gizmo; }
		TSharedPtr<FDskRigViewport> Guide() const { return static_cast<FSkillViewportClient&>(*Client).Rig; }
		TWeakPtr<SDskPreview> PanelRef;

		virtual FReply OnPreviewMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event) override
		{
			const auto Panel = PanelRef.Pin();
			int32 KeyTime = INDEX_NONE;
			if (Panel && Guide() && !Event.IsShiftDown() && Event.GetEffectingButton() == EKeys::LeftMouseButton
				&& Guide()->Begin(Geo, Event, KeyTime))
			{
				if (Panel->OnRigPick) { Panel->OnRigPick(Guide()->Selected, KeyTime); }
				else { Panel->Sample(KeyTime); }
				Client->Invalidate();
				return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this), EFocusCause::Mouse);
			}
			if (!Event.IsShiftDown() && Event.GetEffectingButton() == EKeys::LeftMouseButton && Handles().Begin(Geo, Event))
			{
				Client->Invalidate();
				return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this), EFocusCause::Mouse);
			}
			const auto Shapes = static_cast<FSkillViewportClient&>(*Client).Shapes;
			const auto Selected = Shapes ? Shapes->Selection() : nullptr;
			if (!Mesh() || !Selected || Selected->bReadOnly || !Event.IsShiftDown() || Event.GetEffectingButton() != EKeys::LeftMouseButton)
			{
				return SEditorViewport::OnPreviewMouseButtonDown(Geo, Event);
			}
			Resizing = Selected;
			OriginalShape = Selected->Hit;
			GrabX = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()).X;
			return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this), EFocusCause::Mouse);
		}

		virtual FReply OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event) override
		{
			if (Guide() && Guide()->Dragging())
			{
				const auto Panel = PanelRef.Pin();
				if (Panel && Panel->OnRigMove && Guide()->Move(Geo, Event)) { Panel->ApplyViewer(); }
				return FReply::Handled();
			}
			if (Handles().Active())
			{
				Handles().Move(Geo, Event);
				Client->Invalidate();
				return FReply::Handled();
			}
			if (!Resizing) { return SEditorViewport::OnMouseMove(Geo, Event); }
			const double X = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()).X;
			if (Resizing->ScaleFrom(OriginalShape, X - GrabX)) { Client->Invalidate(); }
			return FReply::Handled();
		}

		virtual FReply OnMouseButtonUp(const FGeometry& Geo, const FPointerEvent& Event) override
		{
			if (Guide() && Guide()->Dragging() && Event.GetEffectingButton() == EKeys::LeftMouseButton)
			{
				const auto Panel = PanelRef.Pin();
				FVector Position;
				const FName Id = Guide()->Selected;
				const bool bWrite = Guide()->End(false, Position);
				if (Panel)
				{
					Panel->ApplyViewer();
					if (bWrite && Panel->OnRigMove) { Panel->OnRigMove(Id, Position); }
				}
				return FReply::Handled().ReleaseMouseCapture();
			}
			if (Handles().Active() && Event.GetEffectingButton() == EKeys::LeftMouseButton)
			{
				Handles().End(false);
				Client->Invalidate();
				return FReply::Handled().ReleaseMouseCapture();
			}
			if (!Resizing || Event.GetEffectingButton() != EKeys::LeftMouseButton) { return SEditorViewport::OnMouseButtonUp(Geo, Event); }
			Resizing.Reset();
			return FReply::Handled().ReleaseMouseCapture();
		}

		virtual FReply OnKeyDown(const FGeometry& Geo, const FKeyEvent& Event) override
		{
			if ((Resizing || Handles().Active() || (Guide() && Guide()->Dragging())) && Event.GetKey() == EKeys::Escape)
			{
				CancelResize();
				return FReply::Handled().ReleaseMouseCapture();
			}
			return SEditorViewport::OnKeyDown(Geo, Event);
		}

		virtual void OnMouseCaptureLost(const FCaptureLostEvent& Event) override
		{
			CancelResize();
			SEditorViewport::OnMouseCaptureLost(Event);
		}

		virtual void OnFocusLost(const FFocusEvent& Event) override
		{
			CancelResize();
			SEditorViewport::OnFocusLost(Event);
		}

		void CancelResize()
		{
			if (Client && Guide() && Guide()->Dragging())
			{
				FVector Ignored;
				Guide()->End(true, Ignored);
				if (const auto Panel = PanelRef.Pin()) { Panel->ApplyViewer(); }
			}
			if (Client && Handles().Active()) { Handles().End(true); Client->Invalidate(); }
			if (Resizing)
			{
				Resizing->Hit = OriginalShape;
				Resizing.Reset();
				Client->Invalidate();
			}
		}

		void ThemeChanged(FGuid)
		{
			Client->Invalidate();
		}

		virtual void Tick(const FGeometry& Geo, double Now, float Delta) override
		{
			SEditorViewport::Tick(Geo, Now, Delta);
			if (Effects.Tick()) { Client->Invalidate(); }
			const FVector2f Size = Geo.GetLocalSize();
			if (Mesh() && Size.X > 0 && Size.Y > 0 && !Size.Equals(LastSize, 1.f))
			{
				const bool bInitial = LastSize.IsNearlyZero();
				LastSize = Size;
				if (!FreeCamera.IsSet() || bInitial) { Frame(); }
			}
		}

		void Frame(bool bBodyOnly = false)
		{
			if (!Mesh()) { return; }
			// Asset binding can precede the first layout pass. Fit the height using the actual viewport aspect.
			const auto Box = Mesh()->GetBounds();
			const double Aspect = FMath::Max(1.f, LastSize.X / FMath::Max(1.f, LastSize.Y));
			if (!bBodyOnly && Guide() && Guide()->Enabled() && Guide()->Count() > 0)
			{
				FMinimalViewInfo Base;
				Base.FOV = 48.f;
				Guide()->Fit(Aspect, Base);
				if (FreeCamera.IsSet()) { FreeCamera = Base; }
				else { PositionCamera(Base); }
				return;
			}
			FVector Center = Box.Origin;
			double Radius = FMath::Max(double(Box.BoxExtent.Z) * 1.32, Box.SphereRadius / Aspect);
			if (Arena && Arena->HasBodies())
			{
				FBox Floor(ForceInit);
				Floor += FVector::ZeroVector;
				for (int32 I = 0; I < Arena->Count; ++I) { Floor += Arena->Location(I); }
				Center += Floor.GetCenter();
				Radius = FMath::Max(Radius, (Floor.GetExtent().Size() + 105.) / Aspect);
			}
			// A performance may take the camera before the first layout. Fit its return
			// target to the actual viewport without disturbing the live shot.
			if (FreeCamera.IsSet())
			{
				auto& Base = FreeCamera.GetValue();
				Base.Location = Center - Base.Rotation.Vector() * (Radius * Aspect / FMath::Tan(FMath::DegreesToRadians(Base.FOV * .5)));
				return;
			}
			const double Distance = Radius * Aspect / FMath::Tan(FMath::DegreesToRadians(Client->ViewFOV * 0.5));
			Client->SetLookAtLocation(Center);
			Client->SetViewLocation(Center - Client->GetViewRotation().Vector() * Distance);
			Client->Invalidate();
		}

		void PositionCamera(const FMinimalViewInfo& Desired)
		{
			Client->SetViewLocation(Desired.Location);
			Client->SetViewRotation(Desired.Rotation);
			Client->ViewFOV = Desired.FOV;
			Client->Invalidate();
		}

		void ReleaseCamera()
		{
			bSampledCamera = false;
			static_cast<FSkillViewportClient&>(*Client).Applied.Reset();
			if (FreeCamera.IsSet())
			{
				PositionCamera(FreeCamera.GetValue());
				FreeCamera.Reset();
			}
		}

		void EvaluateCamera(const FDskCameraPreview& Camera, int32 Ms)
		{
			if (!FreeCamera.IsSet())
			{
				auto& Base = FreeCamera.Emplace();
				Base.Location = Client->GetViewLocation();
				Base.Rotation = Client->GetViewRotation();
				Base.FOV = Client->ViewFOV;
			}
			FMinimalViewInfo Desired;
			if (Guide() && Guide()->Enabled())
			{
				bSampledCamera = Guide()->SampleMs == Ms;
				Desired = bSampledCamera ? Guide()->Lens : FreeCamera.GetValue();
				static_cast<FSkillViewportClient&>(*Client).Applied = Desired;
			}
			else
			{
				static_cast<FSkillViewportClient&>(*Client).Applied.Reset();
				bSampledCamera = Camera.Sample(Body, Ms, FreeCamera.GetValue(), Desired, Arena ? Arena->Target() : nullptr);
			}
			PositionCamera(Desired);
		}

		void SetLocalRig(bool bUseLocalRig)
		{
			if (bLocalRig == bUseLocalRig) { return; }
			bLocalRig = bUseLocalRig;
			// Stable front fill for comparing local EV across shots. No change to the level or per-policy lighting.
			Fill->SetIntensity(bLocalRig ? 4.2f : 1.05f);
			if (!Arena || !Arena->HasBodies())
			{
				Fill->SetWorldRotation(bLocalRig ? FRotator(-22, -66, 0) : FRotator(-16, -146, 0));
			}
			Client->Invalidate();
		}

		void SetExposure(float Compensation)
		{
			// A larger fixed EV100 darkens the renderer, opposite to exposure compensation.
			const float Value = BaseEV - Compensation;
			if (Client->ExposureSettings.FixedEV100 != Value)
			{
				Client->ExposureSettings.FixedEV100 = Value;
				Client->Invalidate();
			}
		}

		void ResetView()
		{
			ReleaseCamera();
			if (Arena && Arena->HasBodies())
			{
				const double Heading = Arena->Location(0).Rotation().Yaw - 82.;
				Client->SetViewRotation(FRotator(-7.f, Heading, 0));
				Scene->SetLightDirection(FRotator(-39., Heading - 32., 0));
				Fill->SetWorldRotation(FRotator(-14., Heading + 54., 0));
			}
			else
			{
				Client->SetViewRotation(FRotator(-9.f, 135.f, 0.f));
				Scene->SetLightDirection(FRotator(-32.f, 112.f, 0.f));
				Fill->SetWorldRotation(bLocalRig ? FRotator(-22, -66, 0) : FRotator(-16, -146, 0));
			}
			Frame();
		}

		void Front(const FTransform& Actor)
		{
			ReleaseCamera();
			const double Heading = Actor.GetRotation().Rotator().Yaw + 180.;
			Client->SetViewRotation(FRotator(-4., Heading, 0.));
			Scene->SetLightDirection(FRotator(-32., Heading - 24., 0.));
			Fill->SetWorldRotation(FRotator(-14., Heading + 52., 0.));
			Frame(true);
		}

		void ToggleFloor()
		{
			auto& Camera = static_cast<FSkillViewportClient&>(*Client);
			Camera.bFloor = !Camera.bFloor;
			Camera.Invalidate();
		}

		void SetBody(USkeletalMesh* Asset)
		{
			Outfit.Reset();
			for (auto& Partner : PartnerOutfits) { Partner.Reset(); }
			ReleaseCamera();
			Effects.Reset();
			if (Arena)
			{
				if (!Asset) { Arena->Reset(); }
				Arena->Invalidate(true);
			}
			Body->SetSkinnedAssetAndUpdate(Asset);
			if (!Asset && Weapon) { Weapon->SetVisibility(false); }
			if (Asset) { ResetView(); }
			Client->Invalidate();
		}

		USkeletalMesh* Mesh() const { return Cast<USkeletalMesh>(Body->GetSkinnedAsset()); }
		void UpdateWeapon(const FDskPreviewProfile& Profile)
		{
			if (!Weapon) { return; }
			const bool bVisible = Weapon->GetStaticMesh() && Mesh() && Body->DoesSocketExist(Profile.Socket);
			Weapon->SetVisibility(bVisible);
			if (bVisible)
			{
				// Poseable mesh transforms are evaluated on demand, including reverse scrubbing.
				Weapon->SetWorldTransform(Profile.Grip * Body->GetSocketTransform(Profile.Socket));
			}
		}
		void SampleOutfits(FName SetId, int32 Ms, bool bFinisher)
		{
			// Only the plugin that recognizes the loaded set may add geometry. Bind the
			// presentation to the sampled pose and never use a gameplay actor as owner.
			Outfit.Sample(SetId, Body, Weapon && Weapon->IsVisible() ? Weapon : nullptr, Ms, bFinisher);
			const FName Opponent = Arena && Arena->HasBodies() ? OutfitOpponent(SetId) : NAME_None;
			for (int32 I = 0; I < FDskSparring::Capacity; ++I)
			{
				auto* Target = Opponent.IsNone() ? nullptr : Arena->PartnerBody(I);
				if (Target && Target->IsVisible()) { PartnerOutfits[I].Sample(Opponent, Target, nullptr, Ms, bFinisher); }
				else { PartnerOutfits[I].Reset(); }
			}
		}
		void Pose(FName State, const FDreamSkillAction& Action, int32 AtMs, TConstArrayView<FDskPoseLayer> Input, FString& Error, int32* Count = nullptr, UAnimSequence* Stand = nullptr)
		{
			if (Mesh())
			{
				if (Arena) { Arena->Update(Scene.Get(), *Body, Action, Input, AtMs); }
				const int32 Local = FMath::Min(AtMs, FMath::Max(0, Action.DurationMs - 1));
				if (Arena && Arena->Received.bReacting && Local == AtMs)
				{
					TArray<FDskPoseLayer> Pose(Input);
					Arena->AddHeroReaction(*Body, Pose, AtMs);
					SamplePoseLayers(*Body, Local, Pose, Error, Count);
				}
				else if (Stand)
				{
					FDskPoseLayer Still;
					Still.Layer.EndMs = 1;
					Still.Layer.Sync = EDreamSkillSync::Master;
					Still.bLockRootMotion = true;
					Still.Sequence = Stand;
					SamplePoseLayers(*Body, 0, MakeArrayView(&Still, 1), Error);
				}
				else { SamplePoseLayers(*Body, Local, Input, Error, Count); }
				if (Action.View.bEnabled && Action.Motions.IsEmpty() && !Body->BoneSpaceTransforms.IsEmpty() &&
					!Action.Clips.ContainsByPredicate([](const auto& Clip) { return Clip.Track == TEXT("anim"); }))
				{
					// A preview-only clip must not carry an otherwise stationary caster away from the authored shots.
					Body->BoneSpaceTransforms[0] = Mesh()->GetRefSkeleton().GetRefBonePose()[0];
					Body->RefreshBoneTransforms();
				}
				Body->UpdateBounds();
				Body->MarkRenderDynamicDataDirty();
				Effects.Sample(Scene.Get(), Body, State, &Action, AtMs);
			}
			Client->Invalidate();
		}

	private:
		friend class FDskPreviewSample;
		friend class SDskPreview;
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
			Result->ExposureSettings.FixedEV100 = BaseEV;
			return Result;
		}

		TSharedRef<FPreviewScene> Scene = MakeShared<FPreviewScene>(FPreviewScene::ConstructionValues()
			.SetLightRotation(FRotator(-32.f, 112.f, 0.f)).SetLightBrightness(2.55f)
			.SetCreatePhysicsScene(false).SetTransactional(false));
		UDirectionalLightComponent* Fill = nullptr;
		UPoseableMeshComponent* Body = nullptr; // Referenced by Scene.
		UStaticMeshComponent* Weapon = nullptr; // Referenced by Scene.
		// Declared after Scene so accessories unregister while their preview world is alive.
		FSceneOutfit Outfit;
		FSceneOutfit PartnerOutfits[FDskSparring::Capacity];
		FDskEffectPreview Effects;
		TSharedPtr<FDskSparring> Arena;
		TSharedPtr<FShapeDraft> Resizing;
		FDreamSkillHitDefinition OriginalShape;
		double GrabX = 0;
		TOptional<FMinimalViewInfo> FreeCamera;
		bool bLocalRig = false;
		static constexpr float BaseEV = -.4f;
		bool bSampledCamera = false;
		FVector2f LastSize = FVector2f::ZeroVector;
	};

	void SDskPreview::Construct(const FArguments&)
	{
		Rig = MakeShared<FDskRigViewport>();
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
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12, 0, 7, 0)[Studio::Label(TEXT("主动画"), FStyleColors::Foreground, 9)]
				+ SHorizontalBox::Slot().FillWidth(1)
				[
					SNew(SObjectPropertyEntryBox).DisplayThumbnail(false)
					.AllowedClass(UAnimSequenceBase::StaticClass())
					.OnShouldFilterAsset_Lambda([](const FAssetData& Asset) { return !Asset.IsInstanceOf(UAnimSequence::StaticClass()) && !Asset.IsInstanceOf(UAnimMontage::StaticClass()); })
					.IsEnabled_Lambda([this] { return View && View->Mesh() && !Current.IsNone(); })
					.ObjectPath_Lambda([this]
					{
						const auto* Asset = Bound(PrimaryKey());
						return Asset ? Asset->GetPathName() : FString();
					})
				.OnObjectChanged_Lambda([this](const FAssetData& Asset)
				{
					FString Error;
						if (!BindAsset({}, Asset.GetAsset(), Error)) { Message = FText::FromString(Error); }
				})
				], FMargin(10, 5))
			]
			+ SVerticalBox::Slot().AutoHeight()[ViewerBar()]
			+ SVerticalBox::Slot().FillHeight(1)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()[Studio::Surface(FStyleColors::Recessed, SAssignNew(Host, SBox))]
				+ SOverlay::Slot().VAlign(VAlign_Bottom).HAlign(HAlign_Right).Padding(6, 5, 8, 8)[RigOverlay()]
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
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SBox).Visibility_Lambda([this] { return (StageCamera.HasCamera() || Rig->Enabled()) && (!Action.View.bEnabled || LocalView.bActive)
							? EVisibility::Visible : EVisibility::Collapsed; })
						[
							Studio::Surface(FStyleColors::SelectParent, Studio::Click(
								SNew(STextBlock).Font(Studio::Font(9, true))
								.Text_Lambda([this] { return bFollowCamera ? FText::FromString(FString::Printf(TEXT("退出镜头   %.1f°"), ViewAngle())) : INVTEXT("跟随镜头"); })
								.ColorAndOpacity_Lambda([this] { return bFollowCamera ? FStyleColors::AccentBlue : FStyleColors::ForegroundHeader; }),
								[this] { FollowCamera(!bFollowCamera); }, TEXT("在主视口跟随最终机位，退出后恢复自由视角。"), FMargin(8, 5)), 0, true)
						]
					]
					+ SHorizontalBox::Slot().AutoWidth()[SNew(SBox).Visibility_Lambda([this] { return ShowPartners ? EVisibility::Visible : EVisibility::Collapsed; })
						[Studio::Tool("Icons.Blueprint", TEXT("对战"), [this] { if (ShowPartners) { ShowPartners(); } }, TEXT("打开多角色对战预览"))]]
					+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool(NAME_None, TEXT("正面"), [this] { FrontView(); },
						TEXT("按角色基准调整正面视角，退出跟随镜头。"))]
					+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Visible", TEXT("网格"), [this] { View->ToggleFloor(); }, TEXT("切换地面参考线，间距 50 cm"))]
					+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Refresh", TEXT("复位"), [this] { FollowCamera(false); View->ResetView(); }, TEXT("重置预览相机"))]
				]
				+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(12, 8)
				[
					SNew(STextBlock).Font(Studio::Font(9)).AutoWrapText(true).Visibility(EVisibility::HitTestInvisible)
						.ColorAndOpacity_Lambda([this] { return Message.IsEmpty() ? FStyleColors::Foreground : FStyleColors::Warning; })
						.Text_Lambda([this]
						{
							if (!Message.IsEmpty()) { return Message; }
							if (!View || !View->Mesh()) { return FText::GetEmpty(); }
							if (!PlanError.IsEmpty()) { return FText::FromString(PlanError); }
							if (!PoseError.IsEmpty()) { return FText::FromString(PoseError); }
							if (bReferencePose && ReferencePose)
							{
								return FText::FromString(TEXT("参考姿势    ·    ") + ReferencePose->GetName() + TEXT("    /    主动画未绑定"));
							}
							if (!Plan.Layers.IsEmpty() && !Bound(PrimaryKey()) && !Arena->bEnabled && !Action.View.bEnabled)
							{
								return FText::FromString(TEXT("主动画未绑定    ·    ") + PrimaryKey().ToString() + TEXT("    /    请在资源面板选择序列"));
							}
							if (!Rig->Error.IsEmpty()) { return FText::FromString(Rig->Error); }
							if (Rig->Enabled() && !bFollowCamera)
							{
								return Rig->Selected.IsNone() ? INVTEXT("拖动菱形调整机位    ·    Esc 取消")
									: FText::FromString(TEXT("关键点    /    ") + Rig->Selected.ToString().Left(16));
							}
							FString Summary = FString::Printf(TEXT("动画 %d 层    ·    特效 %d"), LayerCount, ActiveEffects());
							if (Action.Space.bEnabled)
							{
								Summary = TEXT("离线机位    ·    ") + SpaceStatus() + TEXT("    ·    未加载独立世界");
							}
							if (Arena->bEnabled)
							{
								return FText::FromString(FString::Printf(TEXT("主角 + %d 名对手    ·    命中 %d    ·    受击 %d"),
									Arena->Count, Arena->Hits(), Arena->Received.Count));
							}
							const FString Hint = Shapes->Hint(View->Body);
							if (!Hint.IsEmpty()) { Summary += TEXT("    /    ") + Hint; }
							return FText::FromString(Summary);
						})
				]
			]
		];
	}

	void SDskPreview::FrontView()
	{
		if (!PreviewBody()) { return; }
		FollowCamera(false);
		View->Front(StageCamera.ActorFrame(PreviewBody()));
	}

	void SDskPreview::SetMesh(USkeletalMesh* Asset, bool bSample)
	{
		if (!Asset || (ReferencePose && Asset->GetSkeleton() != ReferencePose->GetSkeleton())) { ReferencePose.Reset(); }
		bReferencePose = false;
		if (!View && Asset)
		{
			Host->SetContent(SAssignNew(View, SDskPreviewViewport, Shapes, Arena));
			View->PanelRef = SharedThis(this);
			static_cast<FSkillViewportClient&>(*View->GetViewportClient()).Rig = Rig;
		}
		if (View)
		{
			bFitRig = Rig->Enabled();
			View->SetBody(Asset);
			if (bSample) { Sample(TimeMs); }
		}
	}

	void SDskPreview::InvalidateShape()
	{
		if (View) { View->GetViewportClient()->Invalidate(); }
	}

	UPoseableMeshComponent* SDskPreview::PreviewBody() const
	{
		return View && View->Mesh() ? View->Body : nullptr;
	}

	UStaticMeshComponent* SDskPreview::PreviewWeapon() const
	{
		return View && View->Weapon && View->Weapon->GetStaticMesh() ? View->Weapon : nullptr;
	}

	void SDskPreview::SetWeapon(UStaticMesh* Asset, bool bSample)
	{
		if (!View) { return; }
		View->Outfit.Reset();
		if (!View->Weapon && Asset)
		{
			View->Weapon = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			View->Weapon->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			View->Weapon->SetCastShadow(false);
			View->Scene->AddComponent(View->Weapon, FTransform::Identity);
		}
		if (View->Weapon)
		{
			View->Weapon->SetStaticMesh(Asset);
			if (bSample) { Sample(TimeMs); }
			else { View->UpdateWeapon(Profile); }
			InvalidateShape();
		}
	}

	int32 SDskPreview::ActiveEffects() const
	{
		return View ? View->Effects.NumActive() : 0;
	}

	void SDskPreview::Configure(const FWorkspace& Document, FName State)
	{
		PreviewSetId = Document.Valid() ? Document.Set().SetId : NAME_None;
		StageCamera.Configure(Document, State);
		FString Slot, Local;
		State.ToString().Split(TEXT("."), &Slot, &Local);
		Arena->Configure(Document.Set().Slots.Find(FName(*Slot)));
		const bool bChanged = State != Current;
		const bool bHadRig = Rig->Enabled();
		const auto* Selected = Document.FindAction(State);
		const bool bNewRig = Selected && Selected->CameraRig.bEnabled;
		if (bChanged || !Selected || Action.Space.bEnabled != Selected->Space.bEnabled || Selected->Space.Scene != Action.Space.Scene)
		{
			bSpaceReady = true;
			SkipMs = INDEX_NONE;
			Policy = EDreamSkillViewPolicy::Authored;
		}
		if (bChanged || bHadRig != bNewRig || (!bNewRig && !StageCamera.HasCamera()))
		{
			if (View) { View->ReleaseCamera(); View->SetExposure(0); }
			Policy = EDreamSkillViewPolicy::Authored;
			bFollowCamera = false;
		}
		Current = State;
		Plan = {};
		PlanError.Reset();
		Message = FText::GetEmpty();
		Action = Selected ? *Selected : FDreamSkillAction();
		if (bChanged && Action.View.bEnabled && !bNewRig) { bFollowCamera = StageCamera.HasCamera(); }
		if (Selected)
		{
			const auto& Set = Document.Set();
			for (const auto& Pair : Set.Roles) { Action.Roles.FindOrAdd(Pair.Key, Pair.Value); }
			auto* Context = NewObject<UDreamSkillSet>();
			Context->Channels = Set.Channels;
			Context->ChannelSettings = Set.ChannelSettings;
			Context->AnimSet = Set.AnimSet;
			FDreamSkillAnimPlan::Build(*Context, Action, Plan, PlanError);
		}
		if (View) { View->Effects.Reset(); }
		Rig->Configure(Action, Document.Set().Fingerprint);
		if (bChanged) { Rig->Select(NAME_None); }
		bFitRig = bNewRig && (bChanged || !bHadRig);
		if (bHadRig && !bNewRig && View) { View->ResetView(); }
		const FString Entry = Document.Root() / Document.EntryFile();
		if (Document.Valid() && ProfileEntry != Entry)
		{
			ProfileEntry = Entry;
			FString Error;
			if (!RestoreProfile(Error)) { Message = ProfileStatus = FText::FromString(Error); }
		}
		if (!Profile.Mesh.IsNull() || !Profile.MeshToActor.Equals(FTransform::Identity))
		{
			StageCamera.SetMeshToActor(Profile.MeshToActor);
		}
		RebuildBindings();
	}

	float SDskPreview::ViewAngle() const
	{
		return View ? View->GetViewportClient()->ViewFOV : 0.f;
	}

	void SDskPreview::SelectRigKey(FName Id)
	{
		Rig->Select(Id);
		InvalidateShape();
	}

	FName SDskPreview::RigKey() const { return Rig->Selected; }
	FString SDskPreview::RigFingerprint() const { return Rig->Revision; }
	int32 SDskPreview::RigPointCount() const { return Rig->Count(); }

	bool SDskPreview::RigBasis(FTransform& Anchor, FTransform& Target) const
	{
		return View && View->Mesh() && Rig->Basis(Anchor, Target);
	}

	bool SDskPreview::RigVisible() const
	{
		return Inset && Rig->Enabled() && Rig->bFree && Rig->SampleMs >= 0 && (!Action.View.bEnabled || LocalView.bActive);
	}

	bool SDskPreview::RigDrawn() const
	{
		return RigVisible() && Inset->Drawn() && Inset->GetCachedGeometry().GetLocalSize().X > 0.f;
	}

	bool SDskPreview::RigFrame(FMinimalViewInfo& Out, int32& SampleMs) const
	{
		if (!Rig->Enabled() || Rig->SampleMs < 0) { return false; }
		if (RigVisible()) { return Inset->Read(Out, SampleMs); }
		SampleMs = Rig->SampleMs;
		Out = Rig->Lens;
		return true;
	}

	float SDskPreview::InsetWidth() const
	{
		const FVector2f Area = Host ? Host->GetCachedGeometry().GetLocalSize() : FVector2f::ZeroVector;
		if (Area.X <= 0 || Area.Y <= 0) { return 160.f; }
		return FMath::Clamp(FMath::Min(Area.X * .33f, (Area.Y - 80.f) * (16.f / 9.f)), 96.f, 340.f);
	}

	TSharedRef<SWidget> SDskPreview::RigOverlay()
	{
		return SNew(SBox)
			.Visibility_Lambda([this] { return RigVisible() ? EVisibility::Visible : EVisibility::Collapsed; })
			.WidthOverride_Lambda([this] { return FOptionalSize(InsetWidth() + 4.f); })
			[
				Studio::Surface(FStyleColors::SelectParent, SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(4, 2)
					[
						SNew(STextBlock).Font(Studio::Font(9, true)).ColorAndOpacity(FStyleColors::ForegroundHeader)
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.Text_Lambda([this] { return FText::FromString(FString::Printf(TEXT("最终机位   ·   %d ms"), Rig->SampleMs)); })
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SAssignNew(InsetHost, SBox).Visibility(EVisibility::HitTestInvisible)
							.HeightOverride_Lambda([this] { return FOptionalSize(InsetWidth() * 9.f / 16.f); })
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(4, 2)
					[
						SNew(STextBlock).Font(Studio::Font(8)).ColorAndOpacity(FStyleColors::ForegroundHeader)
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.Text_Lambda([this]
						{
							const auto& Lens = Rig->Lens;
							return FText::FromString(FString::Printf(TEXT("%.1f°   ·   f/%.1f   ·   %.0f cm"),
								Lens.FOV, Lens.PostProcessSettings.DepthOfFieldFstop, Lens.PostProcessSettings.DepthOfFieldFocalDistance));
						})
					], 2, true)
			];
	}

	void SDskPreview::FollowCamera(bool Enable)
	{
		bFollowCamera = Enable && (StageCamera.HasCamera() || Rig->Enabled());
		ApplyViewer();
	}

	void SDskPreview::SetViewPolicy(EDreamSkillViewPolicy Choice)
	{
		if (!Action.Space.bEnabled && (Choice == EDreamSkillViewPolicy::Full || Choice == EDreamSkillViewPolicy::LowBudget)) { return; }
		Policy = Choice;
		SkipMs = INDEX_NONE;
		bFollowCamera = Choice != EDreamSkillViewPolicy::Off && (Rig->Enabled() ? bFollowCamera : StageCamera.HasCamera());
		Sample(TimeMs);
		if (OnPolicyChanged) { OnPolicyChanged(); }
	}

	FDreamSkillSpaceSample SDskPreview::SpaceSample(int32 AtMs) const
	{
		return FDreamSkillSpacePlayer::Evaluate(Action.Space, Policy, AtMs, bSpaceReady, SkipMs >= 0 && AtMs >= SkipMs);
	}

	void SDskPreview::SetSpaceReady(bool bReady)
	{
		if (!Action.Space.bEnabled) { return; }
		// Replay the selected readiness scenario from the start. No world or view is requested.
		bSpaceReady = bReady;
		SkipMs = INDEX_NONE;
		ApplyViewer();
		if (OnPolicyChanged) { OnPolicyChanged(); }
	}

	void SDskPreview::SkipLocalView(bool bSkip)
	{
		if (!Action.Space.bEnabled) { return; }
		SkipMs = bSkip ? TimeMs : INDEX_NONE;
		ApplyViewer();
		if (OnPolicyChanged) { OnPolicyChanged(); }
	}

	float SDskPreview::ViewEV() const
	{
		return View ? View->GetViewportClient()->ExposureSettings.FixedEV100 : 0.f;
	}

	bool SDskPreview::ViewerCamera() const
	{
		return View && View->bSampledCamera;
	}

	void SDskPreview::ApplyViewer()
	{
		const auto Space = SpaceSample(TimeMs);
		const auto Effective = Action.Space.bEnabled ? Space.LocalPolicy : Policy;
		LocalView = FDreamSkillViewer::Evaluate(Action.View, Effective, TimeMs);
		if (!View) { return; }
		View->SetLocalRig(View->Mesh() && Action.View.bEnabled);
		const bool bActive = !Action.View.bEnabled || LocalView.bActive;
		bool bFollow = bFollowCamera && View->Mesh() && bActive;
		if (Rig->Enabled())
		{
			const bool bSampled = Rig->Sample(View->Body, Arena->Target(), TimeMs, &StageCamera);
			bFollow &= bSampled;
			Rig->bFree = !bFollow;
			if (bSampled)
			{
				if (bFitRig) { View->Frame(); bFitRig = false; }
				if (!Inset) { InsetHost->SetContent(SAssignNew(Inset, SDskRigViewport, View->Scene)); }
				if (bActive && !bFollow)
				{
					Inset->Present(Rig->Lens, TimeMs, SDskPreviewViewport::BaseEV - LocalView.Exposure);
				}
			}
			InvalidateShape();
		}
		View->SetExposure(View->Mesh() && (!Rig->Enabled() || bFollow) ? LocalView.Exposure : 0.f);
		if (bFollow) { View->EvaluateCamera(StageCamera, TimeMs); }
		else { View->ReleaseCamera(); }

		// Match the requested render target, even when the dock is ultrawide or portrait.
		// Keep the actual viewport and hit-test geometry together rather than masking a crop.
		FOptionalSize Ratio;
		if (View->bSampledCamera && !Profile.Mesh.IsNull() && Space.bInside && Space.Size.X > 0 && Space.Size.Y > 0)
		{
			Ratio = FOptionalSize(float(Space.Size.X) / Space.Size.Y);
		}
		Host->SetMinAspectRatio(Ratio);
		Host->SetMaxAspectRatio(Ratio);
	}

	void SDskPreview::Sample(int32 AtMs)
	{
		TimeMs = AtMs;
		Phase = Action.DurationMs > 0 ? FMath::Clamp(float(AtMs) / Action.DurationMs, 0.f, 1.f) : 0.f;
		LayerCount = 0;
		bReferencePose = false;
		PoseError.Reset();
		if (!View || !View->Mesh()) { ApplyViewer(); return; }
		TArray<FDskPoseLayer, TInlineAllocator<6>> Input;
		for (const auto& Layer : Plan.Layers)
		{
			if (auto* Asset = Bound(FName(*Layer.Source)))
			{
				Input.Add({Layer, Cast<UAnimSequence>(Asset), NAME_None, Cast<UAnimMontage>(Asset), Profile.bLockRootMotion});
			}
		}
		if (Plan.Layers.IsEmpty() && PlanError.IsEmpty() && Action.DurationMs)
		{
			if (auto* Asset = Cast<UAnimSequenceBase>(Bound(PrimaryKey())))
			{
				FDreamSkillAnimLayer Main;
				Main.EndMs = Action.DurationMs;
				Main.Sync = EDreamSkillSync::Master;
				Main.bAdditive = Asset->IsValidAdditive();
				auto* Montage = Cast<UAnimMontage>(Asset);
				if (Montage && Montage->SlotAnimTracks.Num() == 1) { Main.Slot = Montage->SlotAnimTracks[0].SlotName; }
				Input.Add({Main, Cast<UAnimSequence>(Asset), NAME_None, Montage, Profile.bLockRootMotion});
			}
		}
		for (const auto& Clip : Action.Clips)
		{
			const FName Key = FDskEffectPreview::Resource(Clip);
			if (!Key.IsNone()) { View->Effects.Bind(Key, Cast<UNiagaraSystem>(Bound(Key))); }
		}
		// A static reference is a visual aid only. Do not inject it into gameplay sampling,
		// a duel, the action resource bindings, or the reported number of animation layers.
		bReferencePose = ReferencePose && Input.IsEmpty() && !Arena->bEnabled && !Action.View.bEnabled
			&& !Rig->Enabled() && !bFollowCamera && PlanError.IsEmpty() && !Plan.Layers.IsEmpty();
		View->Pose(Current, Action, AtMs, Input, PoseError, &LayerCount, bReferencePose ? ReferencePose.Get() : nullptr);
		View->UpdateWeapon(Profile);
		View->SampleOutfits(PreviewSetId, AtMs, Action.View.bEnabled);
		ApplyViewer();
	}

	bool SDskPreview::CanBind(UObject* Asset, FString& Error) const
	{
		if (auto* Sequence = Cast<UAnimSequenceBase>(Asset); Sequence && View && View->Mesh() &&
			Sequence->GetSkeleton() != View->Mesh()->GetSkeleton())
		{
			Error = TEXT("动画与预览网格需要使用同一套骨架。");
			return false;
		}
		return true;
	}

	bool SDskPreview::LoadMannequin()
	{
		// UE 5.8 template sequences serialize an editor model owned by AnimationData.
		// LoadObject cannot recover from PostLoad if that plugin is disabled.
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("AnimationData")))
		{
			Message = INVTEXT("试用 UE 模板人偶需要启用 Animation Data 及 Control Rig。仍可直接创建技能源码。");
			return false;
		}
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
		auto LoadTemplate = [&Root](const TCHAR* Name, UClass* Type) -> UObject*
		{
			const FString Path = Root + TEXT("Mannequins/") + Name;
			return FPackageName::DoesPackageExist(Path) ? StaticLoadObject(Type, nullptr, *(Path + TEXT(".") + FPaths::GetBaseFilename(Path))) : nullptr;
		};
		auto* Opponent = Cast<USkeletalMesh>(LoadTemplate(TEXT("Meshes/SKM_Quinn_Simple"), USkeletalMesh::StaticClass()));
		auto* Stand = Cast<UAnimSequence>(LoadTemplate(TEXT("Anims/Unarmed/MM_Idle"), UAnimSequence::StaticClass()));
		auto* Flinch = Cast<UAnimSequence>(LoadTemplate(TEXT("Anims/Rifle/HitReact/MM_HitReact_Front_Med_01"), UAnimSequence::StaticClass()));
		if (Action.View.bEnabled)
		{
			auto* Charged = Cast<UAnimSequence>(LoadTemplate(TEXT("Anims/Unarmed/Attack/MM_ChargedAttack"), UAnimSequence::StaticClass()));
			if (Charged && Charged->GetSkeleton() == Mesh->GetSkeleton() && !Charged->IsValidAdditive()) { Sequence = Charged; }
		}
		Arena->Defaults(Opponent, Stand, Flinch);
		SetMesh(Mesh);
		if (!Bound(PrimaryKey())) { SetResource(PrimaryKey(), Sequence); }
		if (Plan.Layers.Num() > 1)
		{
			for (const auto& Layer : Plan.Layers)
			{
				const FName Key(*Layer.Source);
				if (Layer.bAdditive || Bound(Key)) { continue; }
				UAnimSequence* Default = Layer.Channel == TEXT("LeftArm") && Stand ? Stand : Sequence;
				if (Key == TEXT("MM_Attack_02") || Key == TEXT("MM_Attack_03"))
				{
					const FString Path = Root + TEXT("Mannequins/Anims/Unarmed/Attack/") + Key.ToString();
					if (FPackageName::DoesPackageExist(Path))
					{
						Default = LoadObject<UAnimSequence>(nullptr, *(Path + TEXT(".") + Key.ToString()));
					}
				}
				if (Default && Default->GetSkeleton() == Mesh->GetSkeleton()) { SetResource(Key, Default); }
			}
		}
		Sample(TimeMs);
		Message = FText::GetEmpty();
		return true;
	}

	void SDskPreview::UpdatePartners(int32 Count, bool Arrange, bool Reframe)
	{
		if (Count > 0 && (!View || !View->Mesh()) && !LoadMannequin()) { return; }
		if (Reframe) { FollowCamera(false); }
		Arena->bEnabled = Count > 0;
		Arena->Count = FMath::Clamp(Count, 1, FDskSparring::Capacity);
		Arena->Active = FMath::Clamp(Arena->Active, 0, Arena->Count - 1);
		Arena->Invalidate(Arrange);
		Sample(TimeMs);
		if (View && Reframe) { View->ResetView(); }
	}

	void SDskPreview::ConfigureTemplate(const Templates::FPreview& Draft)
	{
		PreviewSetId = NAME_None;
		Current = Draft.State;
		Action = Draft.Action;
		Plan = Draft.Plan;
		RebuildBindings();
		Sample(Action.DurationMs / 2);
	}

	bool SDskPreview::CaptureTemplateAssets(FDskTemplateAssets& Out, FString& Error) const
	{
		Error.Reset();
		USkeletalMesh* Mesh = View ? View->Mesh() : nullptr;
		if (Mesh && !Mesh->GetSkeleton()) { Error = TEXT("请选择带骨架的网格。"); return false; }
		for (const auto& Pair : Resources)
		{
			if (!Mesh && Cast<UAnimSequenceBase>(Pair.Value.Get()))
			{
				Error = TEXT("已选动画，请为它选择同骨架的网格，或清空预览。");
				return false;
			}
			if (!CanBind(Pair.Value.Get(), Error)) { return false; }
		}
		if (!PoseError.IsEmpty()) { Error = PoseError; return false; }
		Out.State = Current;
		Out.Mesh.Reset(Mesh);
		Out.Resources = Resources;
		return true;
	}

	bool SDskPreview::ApplyTemplateAssets(const FDskTemplateAssets& Assets, FString& Error)
	{
		Error.Reset();
		if (Current.IsNone() || Assets.State != Current)
		{
			Error = TEXT("预览绑定的入口动作已变化，请重新选择资源。");
			return false;
		}
		// Validate through the normal clip binder before touching the live scene.
		const auto Check = SNew(SDskPreview);
		Check->Current = Current;
		Check->Action = Action;
		Check->Plan = Plan;
		auto* Mesh = Assets.Mesh.Get();
		if (Mesh && !Mesh->GetSkeleton()) { Error = TEXT("预览网格没有骨架。"); return false; }
		for (const auto& Pair : Assets.Resources)
		{
			UObject* Value = Pair.Value.Get();
			const auto* Sequence = Cast<UAnimSequenceBase>(Value);
			if (Sequence && (!Mesh || Sequence->GetSkeleton() != Mesh->GetSkeleton()))
			{
				Error = TEXT("动画与预览网格需要使用同一套骨架。");
				return false;
			}
			const auto* Clip = Action.Clips.FindByPredicate([&](const auto& Row) { return ResourceKey(Row) == Pair.Key; });
			if (!Value || Pair.Key.IsNone() || (!Clip && Pair.Key != PrimaryKey()))
			{
				Error = TEXT("资源缺失或符号已变化  ") + Pair.Key.ToString();
				return false;
			}
			if (!Check->BindAsset(Clip ? Clip->StableId : FGuid(), Value, Error)) { return false; }
		}
		Resources = MoveTemp(Check->Resources);
		Message = FText::GetEmpty();
		SetMesh(Mesh);
		return true;
	}

	void SDskPreview::ClearBindings()
	{
		Host->SetMinAspectRatio(FOptionalSize());
		Host->SetMaxAspectRatio(FOptionalSize());
		ReferencePose.Reset();
		bReferencePose = false;
		ProfileEntry.Reset();
		ProfileRevision.Reset();
		ProfileStatus = FText::GetEmpty();
		Profile = {};
		PreviewSetId = NAME_None;
		StageCamera.ResetActorFrames();
		SetWeapon(nullptr, false);
		if (View) { View->SetBody(nullptr); }
		Rig->Configure({}, {});
		InsetHost->SetContent(SNullWidget::NullWidget);
		Inset.Reset();
		Policy = EDreamSkillViewPolicy::Authored;
		bSpaceReady = true;
		SkipMs = INDEX_NONE;
		LocalView = {};
		bFollowCamera = false;
		if (View) { View->ReleaseCamera(); View->SetExposure(0); }
		Arena->Reset();
		Resources.Reset();
		if (View) { View->Effects.ClearBindings(); }
		Message = FText::GetEmpty();
	}
#if WITH_DEV_AUTOMATION_TESTS
	namespace Tests
	{
#if DSK_WITH_STAGE
		IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCourtFraming, "DreamSkill.Editor.Workspace.CourtFraming",
			EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
		bool FCourtFraming::RunTest(const FString&)
		{
			const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
			FWorkspace Document;
			FString Error;
			if (!TestTrue(TEXT("Compile the blade loadout"), Plugin && Document.Open(
				Plugin->GetBaseDir() / TEXT("Examples/Playground/CourtBlade.dsks"), Error) && Document.Valid())) { return false; }
			const auto Panel = SNew(SDskPreview);
			Panel->Configure(Document, TEXT("Ultimate.Cast"));
			Panel->Sample(1450);
			if (!TestTrue(TEXT("Profiled follow viewport"), Panel->PreviewBody() && Panel->ViewerCamera())) { return false; }
			const auto Client = Panel->View->GetViewportClient();
			const FTransform Actor = Panel->Shots().ActorFrame(Panel->PreviewBody());
			TestTrue(TEXT("Visor is framed at actor height after applying the authored hero transform"),
				Actor.InverseTransformPosition(Client->GetViewLocation()).Equals(FVector(149, -49, 86), .01)
				&& Client->ViewFOV == 39.f);
			auto CheckArea = [&](const TCHAR* Label, FVector2f Size, FVector2f Expected)
			{
				FArrangedChildren Items(EVisibility::Visible);
				Panel->Host->ArrangeChildren(FGeometry::MakeRoot(Size, FSlateLayoutTransform()), Items);
				TestTrue(Label, Items.Num() == 1 && FVector2f(Items[0].Geometry.GetLocalSize()).Equals(Expected, .1f));
			};
			const FVector2f Wide(1800, 540);
			CheckArea(TEXT("Wide dock pillarboxes to Prism"), Wide, FVector2f(960, 540));
			CheckArea(TEXT("Tall dock letterboxes to Prism"), FVector2f(720, 800), FVector2f(720, 405));
			Panel->FollowCamera(false);
			CheckArea(TEXT("Free view fills its dock"), Wide, Wide);
			Panel->FollowCamera(true);
			Panel->SetSpaceReady(false);
			CheckArea(TEXT("Fallback releases the output constraint"), Wide, Wide);
			Panel->SetSpaceReady(true);
			Panel->SetViewPolicy(EDreamSkillViewPolicy::LowBudget);
			CheckArea(TEXT("Low-budget resolution preserves framing"), Wide, FVector2f(960, 540));
			Panel->Sample(2610);
			CheckArea(TEXT("Return is half-open"), Wide, Wide);
			return !HasAnyErrors();
		}
#endif
		IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigViewportTest, "DreamSkill.Editor.Workspace.CameraRigViewport",
			EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		bool FRigViewportTest::RunTest(const FString&)
		{
			auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
			FWorkspace Document;
			FString Error;
			if (!TestTrue(TEXT("Open CameraRig"), Plugin && Document.Open(Plugin->GetBaseDir() / TEXT("Examples/CameraRig/CameraRig.dsks"), Error)
				&& Document.Valid())) { return false; }
			const auto Panel = SNew(SDskPreview);
			const FName Orbit(TEXT("Orbit.Cast"));
			Panel->Configure(Document, Orbit);
			if (!TestTrue(TEXT("Bind live preview scene"), Panel->LoadMannequin() && Panel->RigVisible() && Panel->RigPointCount() == 6))
			{
				AddError(Panel->Rig->Error);
				return false;
			}
			const auto Main = Panel->View->GetViewportClient();
			const auto Final = Panel->Inset->GetViewportClient();
			TestTrue(TEXT("Two camera clients, one preview scene"), Main != Final && Main->GetPreviewScene()
				&& Main->GetPreviewScene() == Final->GetPreviewScene());
			Panel->Sample(1250);
			FMinimalViewInfo Crest, Other;
			int32 Ms = 0;
			FTransform Anchor, Target;
			TestTrue(TEXT("Resolved anchor and target"), Panel->RigBasis(Anchor, Target) && Anchor.IsValid() && Target.IsValid());
			TestTrue(TEXT("Crest frame and physical lens"), Panel->RigFrame(Crest, Ms) && Ms == 1250 && Crest.FOV == 42.f
				&& Crest.PostProcessSettings.bOverride_DepthOfFieldFocalDistance && Crest.PostProcessSettings.bOverride_DepthOfFieldFstop
				&& Crest.PostProcessSettings.DepthOfFieldFocalDistance == 475.f && Crest.PostProcessSettings.DepthOfFieldFstop == 2.8f);
			const FVector FreeLocation = Main->GetViewLocation() + FVector(11., 23., 5.);
			Main->SetViewLocation(FreeLocation);
			Panel->Sample(1250);
			TestTrue(TEXT("Free camera does not alter inset"), Panel->RigFrame(Other, Ms) && Other.Location.Equals(Crest.Location)
				&& Other.Rotation.Equals(Crest.Rotation) && Main->GetViewLocation().Equals(FreeLocation));
			Panel->FollowCamera(true);
			TestTrue(TEXT("Follow applies the same final frame"), !Panel->RigVisible() && Panel->ViewerCamera()
				&& Main->GetViewLocation().Equals(Crest.Location) && Panel->ViewAngle() == 42.f);
			Panel->FollowCamera(false);
			TestTrue(TEXT("Return to previous user view"), Panel->RigVisible() && Main->GetViewLocation().Equals(FreeLocation));
			Panel->SetViewPolicy(EDreamSkillViewPolicy::Off);
			TestFalse(TEXT("Off hides local output"), Panel->RigVisible());
			Panel->SetViewPolicy(EDreamSkillViewPolicy::World);
			TestTrue(TEXT("Restore output while keeping free camera"), Panel->RigVisible() && Main->GetViewLocation().Equals(FreeLocation));

			const auto Lane = SNew(SDskTimeline);
			Lane->Populate(Document.FindAction(Orbit), 60);
			Lane->OnRigPick = [Panel](FName Key, int32 At) { Panel->SelectRigKey(Key); Panel->Sample(At); };
			const auto Geo = FGeometry::MakeRoot(FVector2f(1000.f, 500.f), FSlateLayoutTransform());
			const TSet<FKey> Buttons{EKeys::LeftMouseButton};
			auto Mouse = [&](FVector2f Point) { return FPointerEvent(0, Point, Point, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState()); };
			Lane->OnMouseButtonDown(Geo, Mouse({Lane->X(Geo, 650), Lane->RigTop() + 12}));
			TestTrue(TEXT("Timeline key selects and seeks"), Panel->RigKey() == TEXT("Lift") && Panel->RigFrame(Other, Ms)
				&& Ms == 650 && Other.FOV == 47.f);

			// Supply a deterministic orthographic projection for the Slate gesture, even under NullRHI.
			auto& Rig = *Panel->Rig;
			Rig.Rect = FIntRect(0, 0, 1000, 500);
			Rig.ViewSize = FVector2D(1000., 500.);
			Rig.Inverse = FMatrix(FPlane(500., 0., 0., 0.), FPlane(0., 250., 0., 0.),
				FPlane(0., 0., 1000., 0.), FPlane(0., 0., 0., 1.));
			Rig.Normal = -FVector::UpVector;
			Rig.Hits.Add({FVector2D(200., 100.), 1});
			const FVector Original = Rig.Rig.Keys[1].Position;
			FVector Committed = FVector::ZeroVector;
			int32 Writes = 0;
			Panel->OnRigMove = [&](FName Id, FVector P) { if (Id == TEXT("Lift")) { ++Writes; Committed = P; } };
			for (bool bCancel : { true, false })
			{
				auto& Viewport = *Panel->View;
				Viewport.OnPreviewMouseButtonDown(Geo, Mouse({200, 100}));
				Viewport.OnMouseMove(Geo, Mouse({235, 100}));
				TestTrue(TEXT("Live drag updates only the temporary key"), Rig.Dragging() && !Panel->RigBasis(Anchor, Target)
					&& !Original.Equals(Rig.Rig.Keys[1].Position));
				if (bCancel) { Viewport.OnKeyDown(Geo, FKeyEvent(EKeys::Escape, FModifierKeysState(), 0u, false, 0, 0)); }
				else { Viewport.OnMouseButtonUp(Geo, Mouse({235, 100})); }
				TestTrue(TEXT("Cancel or rejected handoff restores guide"), !Rig.Dragging() && Rig.Rig.Keys[1].Position.Equals(Original)
					&& Writes == (bCancel ? 0 : 1));
			}
			TestTrue(TEXT("Orbit rotation inverted on write"), (Committed - Original).RotateAngleAxis(18., FVector::UpVector).Equals(FVector(35., 0., 0.), .01));
			Panel->Configure(Document, TEXT("Dolly.Cast"));
			Panel->Sample(2000);
			TestTrue(TEXT("Manual dolly frame"), Panel->RigPointCount() == 5 && Panel->RigFrame(Other, Ms)
				&& Ms == 2000 && Other.FOV == 44.f && Other.Location.Equals(FVector(0., 460., 122.)));
			Panel->Configure(Document, NAME_None);
			TestTrue(TEXT("Deselect clears both preview and basis"), !Panel->RigVisible() && !Panel->RigBasis(Anchor, Target)
				&& !Panel->RigFrame(Other, Ms) && !Document.Dirty());
			return !HasAnyErrors();
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskShapeInput, "DreamSkill.Editor.Workspace.ViewportGesture",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDskShapeInput::RunTest(const FString& Parameters)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		FWorkspace Document;
		FString Error;
		if (!TestTrue(TEXT("Load authored shape"), Plugin && Document.Open(Plugin->GetBaseDir() / TEXT("Examples/Layered/Layered.dsks"), Error)
			&& Document.Valid())) { return false; }
		const FName State(TEXT("Strike.Cast"));
		const auto* Action = Document.FindAction(State);
		const auto Shapes = MakeShared<FShapeEditor>();
		if (!Action) { AddError(TEXT("Strike.Cast missing")); return false; }
		for (const auto& Clip : Action->Clips) { if (Clip.Track == TEXT("hit")) { Shapes->Select(Document, Clip.StableId); } }
		const auto Selected = Shapes->Selection();
		if (!TestTrue(TEXT("Local editable hit"), Selected && !Selected->bReadOnly)) { return false; }
		auto Body = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
		if (!TestNotNull(TEXT("Engine preview mesh"), Body)) { return false; }
		auto Viewport = SNew(SDskPreviewViewport, Shapes);
		Viewport->SetBody(Body);
		const FGeometry Geo = FGeometry::MakeRoot(FVector2f(640, 360), FSlateLayoutTransform());
		const FModifierKeysState Shift(true, false, false, false, false, false, false, false, false);
		const TSet<FKey> Buttons{ EKeys::LeftMouseButton };
		const FPointerEvent Start(0, FVector2f(120, 90), FVector2f(120, 90), Buttons, EKeys::LeftMouseButton, 0, Shift);
		const FPointerEvent Move(0, FVector2f(280, 90), FVector2f(120, 90), Buttons, EKeys::LeftMouseButton, 0, Shift);
		const float Before = Selected->Hit.RadiusCm;
		if (!TestTrue(TEXT("Resize interaction starts"), Viewport->OnPreviewMouseButtonDown(Geo, Start).IsEventHandled())) { return false; }
		Viewport->OnMouseMove(Geo, Move);
		TestTrue(TEXT("Resize changes preview only"), Selected->Hit.RadiusCm == 2 * Before && !Document.Dirty());
		Viewport->OnKeyDown(Geo, FKeyEvent(EKeys::Escape, Shift, 0u, false, 0, 0));
		TestEqual(TEXT("Escape reverts"), Selected->Hit.RadiusCm, Before);
		Viewport->OnPreviewMouseButtonDown(Geo, Start);
		Viewport->OnMouseMove(Geo, Move);
		Viewport->OnMouseButtonUp(Geo, Move);
		const auto Original = Document.Set().Fingerprint;
		TestTrue(TEXT("Apply updates the source"), Selected->Apply(Document, Error) && Document.Set().Fingerprint != Original);
		TestTrue(TEXT("Undo with no disk edits"), Document.Undo() && Document.Set().Fingerprint == Original && !Document.Dirty());
		return !HasAnyErrors();
	}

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
			&& !Body->GetOwner())) { return false; }
		FDreamSkillAction TestAction;
		TestAction.DurationMs = 1000;
		FDskPoseLayer Layer;
		Layer.Layer.Sync = EDreamSkillSync::Master;
		Layer.Layer.EndMs = 1000;
		Layer.Sequence = Sequence;
		const TArray<FDskPoseLayer> Layers = { Layer };
		FString Error;
		Viewport->Pose(TEXT("Sword.A1"), TestAction, 250, Layers, Error);
		const auto Hand = Body->GetSocketTransform(TEXT("hand_r"));
		Viewport->Pose(TEXT("Sword.A1"), TestAction, 750, Layers, Error);
		Viewport->Pose(TEXT("Sword.A1"), TestAction, 250, Layers, Error);
		TestTrue(TEXT("Repeatable reverse seek"), Error.IsEmpty() && Body->DoesSocketExist(TEXT("hand_r"))
			&& Hand.Equals(Body->GetSocketTransform(TEXT("hand_r")), 0.001));
		Viewport->Pose(TEXT("Sword.A1"), TestAction, 250, {}, Error);
		TestTrue(TEXT("Restores reference pose"), Error.IsEmpty());
		TestTrue(TEXT("Source packages unchanged"), Mesh->GetPackage()->IsDirty() == bMeshDirty && Sequence->GetPackage()->IsDirty() == bSequenceDirty);
		return !HasAnyErrors();
	}
#endif
}
