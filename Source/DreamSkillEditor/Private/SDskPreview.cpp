// Copyright DreamMoon. All Rights Reserved.

#include "SDskPreview.h"
#include "DskSlate.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetData.h"
#include "DskEffectPreview.h"
#include "DskPoseLayers.h"
#include "DskShapeGizmo.h"
#include "DskWorkspace.h"
#include "NiagaraSystem.h"
#include "Components/PoseableMeshComponent.h"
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

		virtual FReply OnPreviewMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event) override
		{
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
			if ((Resizing || Handles().Active()) && Event.GetKey() == EKeys::Escape)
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

		void Frame()
		{
			if (!Mesh()) { return; }
			// Asset binding can precede the first layout pass. Fit the height using the actual viewport aspect.
			const auto Box = Mesh()->GetBounds();
			const double Aspect = FMath::Max(1.f, LastSize.X / FMath::Max(1.f, LastSize.Y));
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
			bSampledCamera = Camera.Sample(Body, Ms, FreeCamera.GetValue(), Desired, Arena ? Arena->Target() : nullptr);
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

		void ToggleFloor()
		{
			auto& Camera = static_cast<FSkillViewportClient&>(*Client);
			Camera.bFloor = !Camera.bFloor;
			Camera.Invalidate();
		}

		void SetBody(USkeletalMesh* Asset)
		{
			ReleaseCamera();
			Effects.Reset();
			if (Arena)
			{
				if (!Asset) { Arena->Reset(); }
				Arena->Invalidate(true);
			}
			Body->SetSkinnedAssetAndUpdate(Asset);
			if (Asset) { ResetView(); }
			Client->Invalidate();
		}

		USkeletalMesh* Mesh() const { return Cast<USkeletalMesh>(Body->GetSkinnedAsset()); }
		void Pose(FName State, const FDreamSkillAction& Action, int32 AtMs, TConstArrayView<FDskPoseLayer> Input, FString& Error, int32* Count = nullptr)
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
						SNew(SBox).Visibility_Lambda([this] { return StageCamera.HasCamera() && (!Action.View.bEnabled || LocalView.bActive)
							? EVisibility::Visible : EVisibility::Collapsed; })
						[
							Studio::Surface(FStyleColors::SelectParent, Studio::Click(
								SNew(STextBlock).Font(Studio::Font(9, true))
								.Text_Lambda([this] { return bFollowCamera ? FText::FromString(FString::Printf(TEXT("退出镜头   %.1f°"), ViewAngle())) : INVTEXT("跟随镜头"); })
								.ColorAndOpacity_Lambda([this] { return bFollowCamera ? FStyleColors::AccentBlue : FStyleColors::ForegroundHeader; }),
								[this] { FollowCamera(!bFollowCamera); }, TEXT("按当前动作时间采样 DreamStage 机位，关闭后恢复自由视角。"), FMargin(8, 5)), 0, true)
						]
					]
					+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Blueprint", TEXT("对战"), [this] { if (ShowPartners) { ShowPartners(); } }, TEXT("打开多角色对战预览"))]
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
							FString Summary = FString::Printf(TEXT("动画 %d 层    ·    特效 %d"), LayerCount, ActiveEffects());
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

	void SDskPreview::SetMesh(USkeletalMesh* Asset)
	{
		if (!View && Asset) { Host->SetContent(SAssignNew(View, SDskPreviewViewport, Shapes, Arena)); }
		if (View)
		{
			View->SetBody(Asset);
			Sample(TimeMs);
		}
	}

	void SDskPreview::InvalidateShape()
	{
		if (View) { View->GetViewportClient()->Invalidate(); }
	}

	int32 SDskPreview::ActiveEffects() const
	{
		return View ? View->Effects.NumActive() : 0;
	}

	void SDskPreview::Configure(const FWorkspace& Document, FName State)
	{
		StageCamera.Configure(Document, State);
		FString Slot, Local;
		State.ToString().Split(TEXT("."), &Slot, &Local);
		Arena->Configure(Document.Set().Slots.Find(FName(*Slot)));
		const bool bChanged = State != Current;
		if (bChanged || !StageCamera.HasCamera())
		{
			if (View) { View->ReleaseCamera(); View->SetExposure(0); }
			Policy = EDreamSkillViewPolicy::Authored;
			bFollowCamera = false;
		}
		Current = State;
		Plan = {};
		PlanError.Reset();
		Message = FText::GetEmpty();
		const auto* Selected = Document.FindAction(State);
		Action = Selected ? *Selected : FDreamSkillAction();
		if (bChanged && Action.View.bEnabled) { bFollowCamera = StageCamera.HasCamera(); }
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
		RebuildBindings();
	}

	float SDskPreview::ViewAngle() const
	{
		return View ? View->GetViewportClient()->ViewFOV : 0.f;
	}

	void SDskPreview::FollowCamera(bool Enable)
	{
		bFollowCamera = Enable && StageCamera.HasCamera();
		ApplyViewer();
	}

	void SDskPreview::SetViewPolicy(EDreamSkillViewPolicy Choice)
	{
		Policy = Choice;
		bFollowCamera = Choice != EDreamSkillViewPolicy::Off && StageCamera.HasCamera();
		Sample(TimeMs);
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
		LocalView = FDreamSkillViewer::Evaluate(Action.View, Policy, TimeMs);
		if (!View) { return; }
		View->SetLocalRig(View->Mesh() && Action.View.bEnabled);
		View->SetExposure(View->Mesh() ? LocalView.Exposure : 0.f);
		if (bFollowCamera && View->Mesh() && (!Action.View.bEnabled || LocalView.bActive)) { View->EvaluateCamera(StageCamera, TimeMs); }
		else { View->ReleaseCamera(); }
	}

	void SDskPreview::Sample(int32 AtMs)
	{
		TimeMs = AtMs;
		Phase = Action.DurationMs > 0 ? FMath::Clamp(float(AtMs) / Action.DurationMs, 0.f, 1.f) : 0.f;
		LayerCount = 0;
		PoseError.Reset();
		if (!View || !View->Mesh()) { ApplyViewer(); return; }
		TArray<FDskPoseLayer, TInlineAllocator<6>> Input;
		for (const auto& Layer : Plan.Layers)
		{
			if (auto* Asset = Bound(FName(*Layer.Source)))
			{
				Input.Add({Layer, Cast<UAnimSequence>(Asset), NAME_None, Cast<UAnimMontage>(Asset)});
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
				Input.Add({Main, Cast<UAnimSequence>(Asset), NAME_None, Montage});
			}
		}
		for (const auto& Clip : Action.Clips)
		{
			const FName Key = FDskEffectPreview::Resource(Clip);
			if (!Key.IsNone()) { View->Effects.Bind(Key, Cast<UNiagaraSystem>(Bound(Key))); }
		}
		View->Pose(Current, Action, AtMs, Input, PoseError, &LayerCount);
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

	void SDskPreview::ClearBindings()
	{
		Policy = EDreamSkillViewPolicy::Authored;
		LocalView = {};
		bFollowCamera = false;
		if (View) { View->ReleaseCamera(); View->SetExposure(0); }
		Arena->Reset();
		Resources.Reset();
		if (View) { View->Effects.ClearBindings(); }
		Message = FText::GetEmpty();
	}
#if WITH_DEV_AUTOMATION_TESTS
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
