// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskSlate.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::DreamSkill::Editor
{
	/** One origin with a branch per compiled edge. Keep nodes as keyboard-accessible Slate buttons. */
	class SDskBranches final : public SCompoundWidget
	{
		static constexpr float Gap = 24.f, Pitch = 64.f;
		static constexpr float OriginShare = 0.27f, RuleShare = 0.44f;
		int32 Count = 0, Attempt = INDEX_NONE;

	public:
		SLATE_BEGIN_ARGS(SDskBranches) {}
		SLATE_END_ARGS()
		TFunction<void(FName)> OnState;
		TFunction<void(FString, int32)> OnSource;

		void Construct(const FArguments&, FName Current, const TArray<FDreamSkillRoute>& Edges, FGuid Via)
		{
			Count = Edges.Num();
			auto Rows = SNew(SVerticalBox);
			auto Node = [this, Current](FName Id)
			{
				const FName Target = Id == TEXT("End") ? FName(TEXT("Idle")) : Id;
				const FString Caption = Id.ToString();
				return SNew(SButton).ButtonStyle(&Studio::Flat()).ContentPadding(0).HAlign(HAlign_Fill).ToolTipText(FText::FromName(Target))
					.Clipping(EWidgetClipping::ClipToBounds)
					.OnClicked_Lambda([this, Target] { if (OnState) { OnState(Target); } return FReply::Handled(); })
					[Studio::Surface(Target == Current ? FStyleColors::SelectInactive : FStyleColors::Header,
						SNew(SBox).HAlign(HAlign_Center)[Studio::Label(Caption, Target == Current ? FStyleColors::ForegroundHover : FStyleColors::Foreground, 10, true)], FMargin(4, 10), true)];
			};
			for (int32 I = 0; I < Count; ++I)
			{
				const auto& Route = Edges[I];
				const auto& Edge = Route.Edge;
				if (Via.IsValid() && Via == Route.StableId) { Attempt = I; }
				const FString Title = Edge.Id.ToString() + (Route.bOverride ? TEXT(" *") : TEXT(""));
				FString Rule = Edge.Trigger.ToString();
				if (!Edge.Window.IsNone()) { Rule += TEXT(" in ") + Edge.Window.ToString(); }
				FString Detail = StaticEnum<EDreamSkillPriority>()->GetNameStringByValue(int64(Edge.Priority));
				if (Route.bOverride) { Detail += TEXT(" override"); }
				if (!Edge.Guard.IsEmpty()) { Detail += TEXT(" if ") + Edge.Guard; }
				if (!Edge.Fallback.IsNone()) { Detail += TEXT(" else ") + Edge.Fallback.ToString(); }
				const FString Tip = Rule + TEXT("\n") + Detail + TEXT("\n") + Edge.SourceFile + TEXT("  ") + FString::FromInt(Edge.SourceLine);
				Rows->AddSlot().AutoHeight()
				[
					SNew(SBox).HeightOverride(Pitch)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(OriginShare).VAlign(VAlign_Center)
						[
							SNew(SBox).Visibility(I ? EVisibility::Hidden : EVisibility::Visible)[Node(Route.From)]
						]
						+ SHorizontalBox::Slot().AutoWidth()[SNew(SSpacer).Size(FVector2D(Gap, 1))]
						+ SHorizontalBox::Slot().FillWidth(RuleShare).VAlign(VAlign_Center)
						[
							SNew(SButton).ButtonStyle(&Studio::Flat()).ContentPadding(0).HAlign(HAlign_Fill).Clipping(EWidgetClipping::ClipToBounds).ToolTipText(FText::FromString(Tip))
							.OnClicked_Lambda([this, File = Edge.SourceFile, Line = Edge.SourceLine]
							{
								if (OnSource) { OnSource(File, Line); }
								return FReply::Handled();
							})
							[
								Studio::Surface(I == Attempt ? FStyleColors::SelectParent : FStyleColors::Panel, SNew(SVerticalBox)
								+ SVerticalBox::Slot().AutoHeight()
								[
									SNew(SHorizontalBox)
									+ SHorizontalBox::Slot().FillWidth(1)[Studio::Label(Title, I == Attempt ? FStyleColors::Warning : FStyleColors::AccentBlue, 10, true)]
									+ SHorizontalBox::Slot().FillWidth(0.8f).HAlign(HAlign_Right)[Studio::Label(Detail, FStyleColors::Foreground, 8)]
								]
								+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)[Studio::Label(Rule, FStyleColors::Foreground, 9)], FMargin(11, 7), true)
							]
						]
						+ SHorizontalBox::Slot().AutoWidth()[SNew(SSpacer).Size(FVector2D(Gap, 1))]
						+ SHorizontalBox::Slot().FillWidth(1.f - OriginShare - RuleShare).VAlign(VAlign_Center)[Node(Edge.Target)]
					]
				];
			}
			ChildSlot[Rows];
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& ClipRect,
			FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override
		{
			const float Width = FMath::Max(1.f, float(Geometry.GetLocalSize().X) - 2 * Gap);
			const float Stem = Width * OriginShare;
			const float Tip = Gap + Width * (OriginShare + RuleShare);
			auto Line = [&](TArray<FVector2f> Path, bool bActive)
			{
				FSlateDrawElement::MakeLines(Out, Layer, Geometry.ToPaintGeometry(), MoveTemp(Path), ESlateDrawEffect::None,
					(bActive ? FStyleColors::Warning : FStyleColors::Hover2).GetColor(Style), true, 1.75f);
			};
			if (Count > 1)
			{
				Line({{Stem + Gap * 0.45f, Pitch * 0.5f}, {Stem + Gap * 0.45f, Pitch * (Count - 0.5f)}}, false);
			}
			for (int32 I = 0; I < Count; ++I)
			{
				const float Y = (I + 0.5f) * Pitch;
				Line({{Stem + (I ? Gap * 0.45f : 0.f), Y}, {Stem + Gap, Y}}, I == Attempt);
				Line({{Tip, Y}, {Tip + Gap, Y}}, I == Attempt);
				Line({{Tip + Gap - 6, Y - 4}, {Tip + Gap, Y}, {Tip + Gap - 6, Y + 4}}, I == Attempt);
			}
			return SCompoundWidget::OnPaint(Args, Geometry, ClipRect, Out, Layer + 1, Style, bEnabled);
		}
	};

	void SDskWorkspace::DrawRoutes(FGuid Via)
	{
		Routes->ClearChildren();
		Routes->AddSlot().Padding(0, 0, 0, 6)[Studio::Label(TEXT("点击动作切换状态，点击条件定位源码。高亮连线为本次尝试的分支。"), FStyleColors::Foreground, 9)];
		auto Group = [this, Via](const TArray<FDreamSkillRoute>& Edges)
		{
			auto Graph = SNew(SDskBranches, Selected, Edges, Via);
			Graph->OnState = [this](FName State) { Visit(State); };
			Graph->OnSource = [this](FString File, int32 Line) { Reveal(File, Line); };
			Routes->AddSlot().AutoSize()[Graph];
		};
		TArray<FDreamSkillRoute> Outgoing;
		for (const auto& Route : Document->Set().Routes)
		{
			if (Route.From == Selected) { Outgoing.Add(Route); }
			else if (Via.IsValid() && Via == Route.StableId) { Group({Route}); }
		}
		if (!Outgoing.IsEmpty())
		{
			// Expose a rejected attempt even when the remaining outgoing edges require scrolling.
			if (Via.IsValid())
			{
				const int32 Row = Outgoing.IndexOfByPredicate([Via](const auto& Route) { return Route.StableId == Via; });
				if (Row > 0) { Outgoing.Swap(0, Row); }
			}
			Group(Outgoing);
		}
		else if (!Selected.IsNone()) { Routes->AddSlot()[Button(Selected.ToString() + TEXT("   /   Idle"), [this] { Select(TEXT("Idle"), 0); })]; }
		Routes->ScrollToStart();
	}
}
