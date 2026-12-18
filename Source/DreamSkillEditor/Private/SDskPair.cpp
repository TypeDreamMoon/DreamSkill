// Copyright DreamMoon. All Rights Reserved.

#include "SDskPair.h"
#include "DskSlate.h"
#include "DskPairHandles.h"
#include "InputCoreTypes.h"
#include "SceneView.h"
#include "Animation/AnimSequence.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "DreamSkillPairMotion.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "PreviewScene.h"
#include "PrimitiveDrawingUtils.h"
#include "SEditorViewport.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SNullWidget.h"

namespace UE::DreamSkill::Editor
{
	class FPairViewportClient final : public FEditorViewportClient
	{
	public:
		using FEditorViewportClient::FEditorViewportClient;
		virtual FLinearColor GetBackgroundColor() const override { return FStyleColors::Header.GetSpecifiedColor(); }
		virtual void Draw(const FSceneView* InView, FPrimitiveDrawInterface* PDI) override
		{
			FEditorViewportClient::Draw(InView, PDI);
			Handles.bVisible = false;
			if (!bGuides) { return; }
			for (int32 I = -12; I <= 12; ++I)
			{
				const double V = 50. * I;
				const auto Tint = (I ? FStyleColors::Panel : FStyleColors::Secondary).GetSpecifiedColor();
				PDI->DrawLine({V, -600, 0}, {V, 600, 0}, Tint, SDPG_World);
				PDI->DrawLine({-600, V, 0}, {600, V, 0}, Tint, SDPG_World);
			}
			const FVector Roots[] = { Pose.HeroRoot, Pose.PartnerRoot };
			for (int32 Side = 0; Side < 2; ++Side)
			{
				const auto Tint = (Side ? FStyleColors::AccentPurple : FStyleColors::AccentBlue).GetSpecifiedColor();
				const FVector Center = Roots[Side] + FVector(0., 0., 1.);
				DrawCircle(PDI, Center, FVector::ForwardVector, FVector::RightVector, Tint, 27., 48, SDPG_World, .8f, 0.f, true);
				const FVector Forward = Bases[Side].GetUnitAxis(EAxis::Y);
				const FVector Tip = Center + Forward * 34.;
				if (Side == 1)
				{
					Handles.Project(InView->UnconstrainedViewRect, InView->UnscaledViewRect,
						InView->ViewMatrices.GetWorldToClip(), Center, Tip);
					// Hollow, view-facing handles leave the ankle and the floor contact visible.
					const auto& Inverse = InView->ViewMatrices.GetViewToWorld();
					const FVector X = Inverse.GetUnitAxis(EAxis::X), Y = Inverse.GetUnitAxis(EAxis::Y);
					DrawCircle(PDI, Center, X, Y, Tint, 5., 24, SDPG_Foreground, .9f, 0.f, true);
					DrawCircle(PDI, Tip, X, Y, FStyleColors::AccentYellow.GetSpecifiedColor(), 4., 4, SDPG_Foreground, .9f, 0.f, true);
				}
				PDI->DrawLine(Center, Tip, Tint, SDPG_World, .8f, 0.f, true);
				for (double Sign : { -1., 1. })
				{
					PDI->DrawLine(Tip, Tip - 6. * Forward + Sign * 4. * Bases[Side].GetUnitAxis(EAxis::X), Tint, SDPG_World, .8f, 0.f, true);
				}
				if (!Entry.IsNearlyZero())
				{
					const FVector Goal = Bases[Side].GetLocation() + FVector(0., 0., 1.);
					PDI->DrawLine(Goal + Entry, Goal, Tint, SDPG_World, .8f, 0.f, true);
					PDI->DrawPoint(Goal + Entry, Tint, 2.5f, SDPG_World);
				}
			}
			const auto Tint = (Pose.bReachable ? FStyleColors::AccentGreen : FStyleColors::AccentOrange).GetSpecifiedColor();
			const FVector Hand = Pose.From.GetLocation(), Goal = Pose.To.GetLocation();
			PDI->DrawLine(Pose.BeforeIK, Hand, FStyleColors::AccentBlue.GetSpecifiedColor(), SDPG_Foreground, 1.f, 0.f, true);
			PDI->DrawLine(Hand, Goal, Tint, SDPG_Foreground, 2.f, 0.f, true);
			DrawWireSphere(PDI, Goal, Tint, 3.5, 16, SDPG_Foreground, 1.1f, 0.f, true);
			PDI->DrawPoint(Hand, Tint, 1.7f, SDPG_Foreground);
		}

		FDskPairResult Pose{};
		FDskPairHandles Handles;
		FRotator Framing = FRotator(-12., -66., 0.);
		FTransform Bases[2];
		FVector Entry = FVector::ZeroVector;
		bool bGuides = false;
	};

	class SDskPairViewport final : public SEditorViewport
	{
	public:
		SLATE_BEGIN_ARGS(SDskPairViewport) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&, TSharedRef<SDskPair> InPanel)
		{
			PanelRef = InPanel;
			SEditorViewport::Construct(SEditorViewport::FArguments());
			for (auto& Body : Bodies)
			{
				Body = NewObject<UPoseableMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
				Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Scene->AddComponent(Body, FTransform::Identity);
			}
			Scene->DirectionalLight->SetForwardShadingPriority(1);
			auto* Fill = NewObject<UDirectionalLightComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			Fill->SetIntensity(1.25f);
			Fill->SetCastShadows(false);
			Scene->AddComponent(Fill, FTransform(FRotator(-15., -12., 0.)));
			USlateThemeManager::Get().OnThemeChanged().AddSP(SharedThis(this), &SDskPairViewport::ThemeChanged);
			Client->SetViewRotation(FRotator(-12., -66., 0.));
		}

		virtual FReply OnPreviewMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event) override
		{
			const auto Panel = PanelRef.Pin();
			const auto& Handles = static_cast<FPairViewportClient&>(*Client).Handles;
			const FVector2f Size = Geo.GetLocalSize();
			const FVector2f Local = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
			if (!Dragged && Panel && Panel->Binding && Panel->bGuides && Panel->bSampled && Size.X > 0 && Size.Y > 0
				&& Event.GetEffectingButton() == EKeys::LeftMouseButton
				&& Gesture.Begin(Handles, FVector2D(Local) * Handles.Size / FVector2D(Size), Panel->Binding->Offset, Panel->Binding->Yaw))
			{
				Dragged = Panel->Binding;
				if (Panel->OnJump) { Panel->OnJump(Panel->PositionMs); }
				return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this), EFocusCause::Mouse);
			}
			return SEditorViewport::OnPreviewMouseButtonDown(Geo, Event);
		}

		virtual FReply OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event) override
		{
			if (!Dragged) { return SEditorViewport::OnMouseMove(Geo, Event); }
			const auto Panel = PanelRef.Pin();
			const FVector2f Size = Geo.GetLocalSize();
			const FVector2f Local = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
			if (Panel && Panel->Binding == Dragged && Size.X > 0 && Size.Y > 0
				&& Gesture.Update(FVector2D(Local) * Gesture.Handles.Size / FVector2D(Size), Dragged->Offset, Dragged->Yaw))
			{
				Panel->Sample(Panel->PositionMs);
			}
			return FReply::Handled();
		}

		virtual FReply OnMouseButtonUp(const FGeometry& Geo, const FPointerEvent& Event) override
		{
			if (!Dragged || Event.GetEffectingButton() != EKeys::LeftMouseButton) { return SEditorViewport::OnMouseButtonUp(Geo, Event); }
			Dragged.Reset();
			return FReply::Handled().ReleaseMouseCapture();
		}

		void CancelDrag()
		{
			if (!Dragged) { return; }
			auto Original = MoveTemp(Dragged);
			Original->Offset = Gesture.Offset;
			Original->Yaw = Gesture.Yaw;
			const auto Panel = PanelRef.Pin();
			if (Panel && Panel->Binding == Original) { Panel->Sample(Panel->PositionMs); }
		}

		virtual FReply OnKeyDown(const FGeometry& Geo, const FKeyEvent& Event) override
		{
			if (!Dragged || Event.GetKey() != EKeys::Escape) { return SEditorViewport::OnKeyDown(Geo, Event); }
			CancelDrag();
			return FReply::Handled().ReleaseMouseCapture();
		}

		virtual void OnMouseCaptureLost(const FCaptureLostEvent& Event) override
		{
			CancelDrag();
			SEditorViewport::OnMouseCaptureLost(Event);
		}

		virtual void OnFocusLost(const FFocusEvent& Event) override
		{
			CancelDrag();
			SEditorViewport::OnFocusLost(Event);
		}

		void ThemeChanged(FGuid) { Client->Invalidate(); }
		virtual void Tick(const FGeometry& Geo, double Now, float Delta) override
		{
			SEditorViewport::Tick(Geo, Now, Delta);
			const FVector2f Size = Geo.GetLocalSize();
			if (Size.X > 0 && Size.Y > 0 && !Size.Equals(LastSize, 1.f)) { LastSize = Size; Frame(); }
		}

		void Frame(bool bReset = false)
		{
			const auto& Camera = static_cast<FPairViewportClient&>(*Client);
			if (bReset) { Client->SetViewRotation(Camera.Framing); }
			const double Aspect = FMath::Max(1.f, LastSize.X / FMath::Max(1.f, LastSize.Y));
			const FVector Origin = Camera.Bases[0].GetLocation();
			const FVector Goal = Camera.Bases[1].GetLocation();
			const FVector Center = (Origin + Goal + Camera.Entry) * .5 + FVector(0., 0., 90.);
			const double Radius = FMath::Max(114. * Aspect, ((Goal - Origin).Size() + Camera.Entry.Size()) * .5 + 86.);
			Client->SetLookAtLocation(Center);
			Client->SetViewLocation(Center - Client->GetViewRotation().Vector() * (Radius / FMath::Tan(FMath::DegreesToRadians(Client->ViewFOV * .5))));
			Client->Invalidate();
		}

		bool Sample(SDskPair& Panel)
		{
			const auto A = Panel.Source(0), B = Panel.Source(1);
			const bool bOK = SamplePairPose(Panel.Current, Panel.PositionMs, A, B, *Bodies[0], *Bodies[1],
				Panel.Pose, Panel.Issue, Panel.Time(0), Panel.Time(1));
			auto& Camera = static_cast<FPairViewportClient&>(*Client);
			const auto& Spec = Panel.Current.Pair;
			Camera.Framing = Spec.TravelCm > 0.f ? FRotator(-11., -111., 0.)
				: Spec.ToBone == TEXT("hand_l") || Spec.ToBone == TEXT("hand_r") ? FRotator(-16., -70., 0.) : FRotator(-12., -66., 0.);
			Camera.bGuides = bOK && Panel.bGuides;
			Camera.Bases[0] = A.World;
			Camera.Bases[1] = B.World;
			Camera.Entry = PairEntryOffset(Panel.Current, Panel.Current.DurationMs, A, B);
			if (bOK) { Camera.Pose = Panel.Pose; }
			for (auto* Body : Bodies)
			{
				Body->SetVisibility(bOK);
				Body->UpdateBounds();
				Body->MarkRenderDynamicDataDirty();
			}
			Client->Invalidate();
			return bOK;
		}

		UPoseableMeshComponent* Bodies[2] = {};

	private:
		virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override
		{
			TSharedRef<FEditorViewportClient> Result = MakeShareable(
				new FPairViewportClient(nullptr, &Scene.Get(), SharedThis(this)),
				[KeepAlive = Scene](FEditorViewportClient* Old) { delete Old; });
			Result->SetViewMode(VMI_Lit);
			Result->SetRealtime(false);
			Result->bDrawAxes = false;
			Result->ViewFOV = 43.f;
			Result->ExposureSettings.bFixed = true;
			Result->ExposureSettings.FixedEV100 = -.4f;
			return Result;
		}
		FVector2f LastSize = FVector2f::ZeroVector;
		TWeakPtr<SDskPair> PanelRef;
		TSharedPtr<SDskPair::FBinding> Dragged;
		FDskPairDrag Gesture;
		TSharedRef<FPreviewScene> Scene = MakeShared<FPreviewScene>(FPreviewScene::ConstructionValues()
			.SetLightRotation(FRotator(-39., -106., 0.)).SetLightBrightness(2.6f)
			.SetCreatePhysicsScene(false).SetTransactional(false));
	};

	void SDskPair::Construct(const FArguments&)
	{
		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Toolbar()]
			+ SVerticalBox::Slot().FillHeight(1)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()[SAssignNew(Host, SBox).Visibility_Lambda([this] { return bSampled ? EVisibility::Visible : EVisibility::Collapsed; })]
				+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
				[
					SNew(SVerticalBox).Visibility_Lambda([this] { return bSampled ? EVisibility::Collapsed : EVisibility::Visible; })
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Studio::Glyph("Duel", FStyleColors::AccentBlue, 32)]
					+ SVerticalBox::Slot().AutoHeight().Padding(8)
					[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]
					{
						if (!Binding) { return INVTEXT("请选择包含双人交互的动作"); }
						return Issue.IsEmpty() ? INVTEXT("在动作属性中选择双方网格，或载入 UE 模板人偶") : FText::FromString(Issue);
					})]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
					[Studio::Surface(FStyleColors::SelectParent, Studio::Click(
						SNew(STextBlock).ColorAndOpacity(FStyleColors::AccentBlue)
							.Text_Lambda([this] { return Binding ? INVTEXT("载入 UE 模板人偶") : INVTEXT("打开双人交互示例"); }),
						[this] { if (Binding) { LoadExample(); } else if (OnExample) { OnExample(); } }, {}, FMargin(10, 6)), 0, true)]
				]
			]
			+ SVerticalBox::Slot().AutoHeight()[Footer()]
		];
	}

	void SDskPair::ClearBindings()
	{
		Binding.Reset();
		Bindings.Reset();
		for (auto& Asset : Templates) { Asset.Reset(); }
		Host->SetContent(SNullWidget::NullWidget);
		View.Reset();
		bSampled = false;
		Current = {};
	}

	void SDskPair::Configure(const FDreamSkillAction* Action)
	{
		Binding.Reset();
		Hold[0] = Hold[1] = INDEX_NONE;
		Issue.Reset();
		bSampled = false;
		if (!Action || !Action->Pair.bEnabled) { Current = {}; return; }
		Current = *Action;
		auto& Saved = Bindings.FindOrAdd(Action->StableId);
		if (!Saved)
		{
			Saved = MakeShared<FBinding>();
			Saved->Offset.X = Current.Pair.DistanceCm;
			for (int32 I = 0; I < 2; ++I)
			{
				Saved->Mesh[I].Reset(Templates[I].Get());
				Saved->Sequence[I].Reset(Templates[2].Get());
			}
		}
		Binding = Saved;
		Sample(0);
		Frame();
	}

	FDskPairSource SDskPair::Source(int32 Index) const
	{
		if (!Binding) { return {}; }
		// UE mannequin meshes face local +Y. The motion solver works in actor +X.
		const FTransform World(FRotator(0., Index ? Binding->Yaw - 90. : -90., 0.), Index ? Binding->Offset : FVector::ZeroVector);
		return { Cast<USkeletalMesh>(Binding->Mesh[Index].Get()), Cast<UAnimSequence>(Binding->Sequence[Index].Get()), World };
	}

	void SDskPair::Sample(int32 AtMs)
	{
		if (!Binding) { return; }
		PositionMs = FMath::Clamp(AtMs, 0, Current.DurationMs);
		Issue.Reset();
		bSampled = false;
		if (!Source(0).Mesh || !Source(1).Mesh) { return; }
		if (!View) { Host->SetContent(SAssignNew(View, SDskPairViewport, SharedThis(this))); }
		for (int32 I = 0; I < 2; ++I)
		{
			if (View->Bodies[I]->GetSkinnedAsset() != Source(I).Mesh) { View->Bodies[I]->SetSkinnedAssetAndUpdate(Source(I).Mesh); }
		}
		bSampled = View->Sample(*this);
	}

	bool SDskPair::HasBodies() const
	{
		if (!View || !bSampled) { return false; }
		const auto* A = View->Bodies[0];
		const auto* B = View->Bodies[1];
		return A && B && A != B && A->IsRegistered() && B->IsRegistered() && A->GetSkinnedAsset() && B->GetSkinnedAsset()
			&& A->GetWorld() && B->GetWorld() == A->GetWorld() && A->GetWorld()->WorldType == EWorldType::EditorPreview
			&& A->GetBoneIndex(Current.Pair.FromBone) != INDEX_NONE && B->GetBoneIndex(Current.Pair.ToBone) != INDEX_NONE;
	}

	void SDskPair::Frame()
	{
		if (View && Binding) { View->Frame(true); }
	}

	void SDskPair::ToggleHold(int32 Index)
	{
		if (!Binding || (Index != 0 && Index != 1)) { return; }
		Hold[Index] = Hold[Index] < 0 ? PositionMs : INDEX_NONE;
		if (OnHold) { OnHold(Hold[0], Hold[1]); }
		Sample(PositionMs);
	}

	void SDskPair::Resume()
	{
		Hold[0] = Hold[1] = INDEX_NONE;
		if (OnHold) { OnHold(INDEX_NONE, INDEX_NONE); }
		Sample(PositionMs);
	}

	void SDskPair::ResetPlacement()
	{
		if (!Binding) { return; }
		Binding->Offset = FVector(Current.Pair.DistanceCm, 0., 0.);
		Binding->Yaw = 180.;
		Sample(PositionMs);
		Frame();
	}

	void SDskPair::Align()
	{
		if (!Binding) { return; }
		FTransform Hero, Partner;
		FName Variant;
		FString Error;
		const FTransform Input(FRotator(0., Binding->Yaw, 0.), Binding->Offset);
		if (!FDreamSkillPairMotion::Solve(FTransform::Identity, Input, Current.Pair, Hero, Partner, Variant, Error))
		{
			if (OnMessage) { OnMessage(TEXT("站位求解失败    ·    ") + Error); }
			return;
		}
		const FTransform Relative = Partner.GetRelativeTransform(Hero);
		Binding->Offset = Relative.GetLocation();
		Binding->Yaw = Relative.Rotator().Yaw;
		Sample(PositionMs);
		Frame();
		if (OnMessage) { OnMessage(TEXT("已按 ") + Variant.ToString() + TEXT(" 变体对齐预览。未检查关卡障碍与地面。")); }
	}
}
