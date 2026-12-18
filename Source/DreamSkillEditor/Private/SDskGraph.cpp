// Copyright DreamMoon. All Rights Reserved.

#include "SDskGraph.h"
#include "DskSlate.h"
#include "DskWorkspace.h"
#include "InputCoreTypes.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SOverlay.h"

namespace UE::DreamSkill::Editor
{
	void SDskGraph::Construct(const FArguments&, TSharedRef<FWorkspace> InDocument)
	{
		Document = InDocument;
		SetClipping(EWidgetClipping::ClipToBounds);
		ChildSlot
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(Top)[Toolbar()]]
				+ SVerticalBox::Slot().FillHeight(1)[SNew(SSpacer).Size(FVector2D(220, 110))]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox).HeightOverride(Bottom)
					[
						Studio::Surface(FStyleColors::Panel, SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
						[
							SNew(STextBlock).Font(Studio::Font(9)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
							.Text_Lambda([this]
							{
								if (!Notice.IsEmpty()) { return FText::FromString(Notice); }
								if (Gesture == EGesture::Connect) { return INVTEXT("松开以连接目标节点   ·   Esc 取消"); }
								if (Attempt.IsValid()) { return INVTEXT("橙色连线标记本轮回放尝试的转移"); }
								return INVTEXT("拖动右侧端口连线   ·   单击连线编辑   ·   空白处拖动平移");
							})
						]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
						[
							SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground)
							.Text_Lambda([this] { return FText::FromString(FString::Printf(TEXT("%d 节点   %d 转移    %d%%"),
								Cards.Num(), Wires.Num(), FMath::RoundToInt(Scale * 100))); })
						], FMargin(10, 2))
					]
				]
			]
			+ SOverlay::Slot()[SAssignNew(Form, SBox).Visibility(EVisibility::Collapsed)]
		];
	}

	void SDskGraph::Populate(FName Current, FGuid Via)
	{
		const FString Key = Document->Root() / Document->Set().SetId.ToString();
		const bool bNew = Scope != Key;
		if (bNew)
		{
			Scope = Key;
			Positions.Reset();
			bGlobal = false;
		}
		const bool bEdited = Revision != Document->Set().Fingerprint;
		if (bNew || bEdited || Selected != Current)
		{
			CloseForm();
			Notice.Reset();
		}
		if (bNew || bEdited || (!bGlobal && (Selected != Current || Via != Attempt)))
		{
			bManualView = false;
			bFit = true;
		}
		Revision = Document->Set().Fingerprint;
		Selected = Current;
		Attempt = Via;
		Rebuild();
	}

	void SDskGraph::Mode(bool Global)
	{
		bGlobal = Global;
		bManualView = false;
		bFit = true;
		Rebuild();
	}

	void SDskGraph::Rebuild()
	{
		CancelDrag();
		Hover = HoverWire = INDEX_NONE;
		Cards.Reset();
		Wires.Reset();
		Invalidate(EInvalidateWidgetReason::Paint);
		if (!Document->Valid() || Selected.IsNone()) { return; }
		const auto& Set = Document->Set();
		const auto* Saved = Positions.Find(bGlobal ? NAME_None : Selected);
		TMap<FName, int32> Indices;
		// Use a one-line title in dense neighborhoods so routing stays legible at fit zoom.
		H = 64.f;
		float Pitch = 104.f;
		auto Place = [&](FName State, int32 Column, float Row)
		{
			if (Indices.Contains(State)) { return; }
			const auto* Action = Document->FindAction(State);
			const FString Caption = Action ? FString::Printf(TEXT("%d ms    ·    %d 片段"), Action->DurationMs, Action->Clips.Num())
				: (State == TEXT("End") ? TEXT("结束动作") : TEXT("宿主状态"));
			const FVector2f* Moved = Saved ? Saved->Find(State) : nullptr;
			const FVector2f Pos = Moved ? *Moved : FVector2f(Column * 284.f, Row * Pitch);
			Indices.Add(State, Cards.Add({State, Pos, Caption, !Action}));
		};
		if (bGlobal)
		{
			TArray<FName> Slots;
			Set.Slots.GetKeys(Slots);
			Slots.Sort(FNameLexicalLess());
			int32 Width = 1;
			for (int32 I = 0; I < Slots.Num(); ++I)
			{
				const auto& Actions = Set.Slots.FindChecked(Slots[I]).Actions;
				Width = FMath::Max(Width, Actions.Num());
				for (int32 J = 0; J < Actions.Num(); ++J)
				{
					Place(FName(*(Slots[I].ToString() + TEXT(".") + Actions[J].Id.ToString())), J, float(I));
				}
			}
			const float Mid = (Slots.Num() - 1) * 0.5f;
			Place(TEXT("Idle"), -1, Mid);
			Place(TEXT("End"), Width, Mid);
			int32 Host = 1;
			for (const auto& Route : Set.Routes)
			{
				for (const FName State : {Route.From, Route.Edge.Target})
				{
					if (!Indices.Contains(State)) { Place(State, -1, Mid + Host++); }
				}
			}
		}
		else
		{
			Place(Selected, 0, 0);
			TArray<FName> Left, Right;
			for (const auto& Route : Set.Routes)
			{
				if (Route.From == Selected || Route.StableId == Attempt) { Right.AddUnique(Route.Edge.Target); }
				if (Route.Edge.Target == Selected || Route.StableId == Attempt) { Left.AddUnique(Route.From); }
			}
			Left.Remove(Selected);
			Right.Remove(Selected);
			for (FName State : Right) { Left.Remove(State); }
			if (FMath::Max(Left.Num(), Right.Num()) >= 4) { H = 34.f; Pitch = 48.f; }
			for (int32 I = 0; I < Left.Num(); ++I) { Place(Left[I], -1, I - (Left.Num() - 1) * 0.5f); }
			for (int32 I = 0; I < Right.Num(); ++I) { Place(Right[I], 1, I - (Right.Num() - 1) * 0.5f); }
		}
		TMap<FIntPoint, TArray<int32>> Bundles;
		for (const auto& Route : Set.Routes)
		{
			const auto& Edge = Route.Edge;
			if (!bGlobal && Route.From != Selected && Edge.Target != Selected && Route.StableId != Attempt) { continue; }
			const int32* A = Indices.Find(Route.From);
			const int32* B = Indices.Find(Edge.Target);
			if (!A || !B) { continue; }
			FString Rule = Edge.Trigger.ToString();
			if (!Edge.Window.IsNone()) { Rule += TEXT("  ·  ") + Edge.Window.ToString(); }
			const FString Name = Edge.Id.ToString() + (Route.bOverride ? TEXT("  ·  覆盖") : TEXT(""));
			const FString Hint = Route.From.ToString() + TEXT(" → ") + Edge.Target.ToString() + TEXT("\n")
				+ Name + TEXT("    ") + Rule + (Edge.Guard.IsEmpty() ? FString() : TEXT("\n") + Edge.Guard)
				+ (Edge.Fallback.IsNone() ? FString() : TEXT("\n回退至 ") + Edge.Fallback.ToString())
				+ TEXT("\n") + Edge.SourceFile + TEXT("  ") + FString::FromInt(Edge.SourceLine);
			Bundles.FindOrAdd(FIntPoint(*A, *B)).Add(Wires.Add({Route.StableId, *A, *B, Name, Rule, Hint}));
		}
		for (const auto& Pair : Bundles)
		{
			for (int32 I = 0; I < Pair.Value.Num(); ++I) { Wires[Pair.Value[I]].Lane = I - (Pair.Value.Num() - 1) * 0.5f; }
		}
	}

	void SDskGraph::Tick(const FGeometry& Geo, double Now, float Delta)
	{
		SCompoundWidget::Tick(Geo, Now, Delta);
		const FVector2f Next(Geo.GetLocalSize());
		if (Next != Size && !bManualView) { bFit = true; }
		Size = Next;
		if (bFit && Size.X > 60 && Size.Y > 90) { Fit(); }
	}

	void SDskGraph::Fit()
	{
		if (Cards.IsEmpty()) { return; }
		FVector2f Min = Cards[0].Pos, Max = Min;
		for (const auto& Card : Cards)
		{
			Min.X = FMath::Min(Min.X, Card.Pos.X);
			Min.Y = FMath::Min(Min.Y, Card.Pos.Y);
			Max.X = FMath::Max(Max.X, Card.Pos.X);
			Max.Y = FMath::Max(Max.Y, Card.Pos.Y);
		}
		Max += FVector2f(W, H);
		for (const auto& Wire : Wires)
		{
			const auto A = Pin(Wire.From, true), B = Pin(Wire.To, false);
			if (B.X - A.X < 40 || (B.X - A.X > 300 && FMath::Abs(A.Y - B.Y) < H))
			{
				Min.Y = FMath::Min(Min.Y, FMath::Min(A.Y, B.Y) - H - 32 - Wire.Lane * 32);
				Min.X = FMath::Min(Min.X, B.X - 26);
				Max.X = FMath::Max(Max.X, A.X + 26);
			}
		}
		const FVector2f Span = Max - Min;
		Scale = FMath::Clamp(FMath::Min((Size.X - 46) / Span.X, (Size.Y - Top - Bottom - 23) / Span.Y), 0.12f, 1.25f);
		Pan = FVector2f(Size.X, Size.Y + Top - Bottom) * 0.5f - (Min + Max) * (0.5f * Scale);
		bManualView = bFit = false;
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void SDskGraph::Zoom(float Factor, FVector2f At)
	{
		const FVector2f Anchor = World(At);
		Scale = FMath::Clamp(Scale * Factor, 0.12f, 2.5f);
		Pan = At - Anchor * Scale;
		bFit = false;
		bManualView = true;
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void SDskGraph::Reveal(FName State, FGuid Route)
	{
		if (!OnSource) { return; }
		if (!Route.IsValid())
		{
			FString Slot, Id;
			State.ToString().Split(TEXT("."), &Slot, &Id);
			const auto* Skill = Document->Set().Slots.Find(FName(*Slot));
			if (Skill)
			{
				const FString File = Skill->SkillId.ToString() + TEXT(".dsk");
				Lang::FDocument Doc;
				TArray<Lang::FDiagnostic> Errors;
				if (Lang::Parse(Document->Draft(File), Doc, Errors, File))
				{
					for (int32 Child : Doc.Nodes[Doc.Root].Children)
					{
						const auto& Node = Doc.Nodes[Child];
						if (Node.Kind == Lang::ENodeKind::Action && Node.Name == Id) { OnSource(File, Node.Span.Line); return; }
					}
				}
			}
		}
		for (const auto& Item : Document->Set().Routes)
		{
			if (Route.IsValid() ? Item.StableId == Route : Item.From == State || Item.Edge.Target == State)
			{
				OnSource(Item.Edge.SourceFile, Item.Edge.SourceLine);
				return;
			}
		}
		Notice = TEXT("未找到可定位的源码。");
	}

	void SDskGraph::CancelDrag()
	{
		if (Gesture == EGesture::Move && Cards.IsValidIndex(Drag)) { Cards[Drag].Pos = Initial; }
		if (Gesture == EGesture::Pan) { Pan = Initial; }
		Gesture = EGesture::None;
		Drag = INDEX_NONE;
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	FReply SDskGraph::OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (Form->GetVisibility() != EVisibility::Collapsed || Gesture != EGesture::None) { return FReply::Handled(); }
		Press = Cursor = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		if (Press.Y < Top || Press.Y > Size.Y - Bottom) { return FReply::Unhandled(); }
		Notice.Reset();
		Drag = INDEX_NONE;
		if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			const FVector2f Point = World(Press);
			Drag = CardAt(Point);
			if (Drag != INDEX_NONE)
			{
				const FName Node = Cards[Drag].State;
				const bool bPort = Node != TEXT("End") && Node != TEXT("Dead")
					&& (Point - Pin(Drag, true)).Size() <= FMath::Max(10.f, 8.f / Scale);
				Gesture = bPort ? EGesture::Connect : EGesture::Move;
				Initial = Cards[Drag].Pos;
			}
			else
			{
				const int32 Wire = WireAt(Point);
				if (Wire != INDEX_NONE) { EditEdge(Wires[Wire].Id); return FReply::Handled().SetUserFocus(SharedThis(this)); }
			}
		}
		else if (Event.GetEffectingButton() != EKeys::RightMouseButton && Event.GetEffectingButton() != EKeys::MiddleMouseButton)
		{
			return FReply::Unhandled();
		}
		if (Drag == INDEX_NONE) { Gesture = EGesture::Pan; Initial = Pan; }
		return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
	}

	FReply SDskGraph::OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (Form->GetVisibility() != EVisibility::Collapsed) { return FReply::Unhandled(); }
		Cursor = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		const FVector2f Delta = Cursor - Press;
		if (Gesture == EGesture::Pan) { Pan = Initial + Delta; bManualView = true; }
		if (Gesture == EGesture::Move) { Cards[Drag].Pos = Initial + Delta / Scale; }
		const FVector2f Point = World(Cursor);
		const int32 Node = CardAt(Point);
		const int32 Wire = Node == INDEX_NONE && Gesture == EGesture::None ? WireAt(Point) : INDEX_NONE;
		if (Node != Hover || Wire != HoverWire || Gesture != EGesture::None)
		{
			Hover = Node;
			HoverWire = Wire;
			FString Tip;
			if (Gesture == EGesture::None && Wire != INDEX_NONE) { Tip = Wires[Wire].Hint; }
			if (Gesture == EGesture::None && Node != INDEX_NONE) { Tip = Cards[Node].State.ToString() + TEXT("\n单击选择，拖动布局，双击定位源码，Delete 删除当前动作"); }
			SetToolTipText(FText::FromString(Tip));
			Invalidate(EInvalidateWidgetReason::Paint);
		}
		return Gesture == EGesture::None ? FReply::Unhandled() : FReply::Handled();
	}

	FReply SDskGraph::OnMouseButtonUp(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (Gesture == EGesture::None)
		{
			if (HasMouseCapture()) { return FReply::Handled().ReleaseMouseCapture(); }
			return FReply::Unhandled();
		}
		const EGesture Ended = Gesture;
		const int32 Index = Drag;
		Gesture = EGesture::None;
		Drag = INDEX_NONE;
		const FVector2f At = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		const FVector2f Delta = At - Press;
		if (Ended == EGesture::Connect)
		{
			const int32 Target = CardAt(World(At));
			if (Target != INDEX_NONE && Delta.Size() > 4) { EditEdge({}, Cards[Index].State, Cards[Target].State); }
			else { Notice = TEXT("请将右侧端口拖到目标节点上。"); }
		}
		if (Ended == EGesture::Move)
		{
			const FName State = Cards[Index].State;
			if (Delta.Size() <= 4)
			{
				Cards[Index].Pos = Initial;
				const FName Choice = State == TEXT("End") ? FName(TEXT("Idle")) : State;
				if (OnState) { OnState(Choice); }
				else { Populate(Choice); }
			}
			else
			{
				Cards[Index].Pos = Initial + Delta / Scale;
				Positions.FindOrAdd(bGlobal ? NAME_None : Selected).Add(State, Cards[Index].Pos);
				bManualView = true;
			}
		}
		Invalidate(EInvalidateWidgetReason::Paint);
		return FReply::Handled().ReleaseMouseCapture();
	}

	FReply SDskGraph::OnMouseButtonDoubleClick(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (Form->GetVisibility() != EVisibility::Collapsed || Event.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
		const FVector2f Point = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		const int32 Index = CardAt(World(Point));
		if (Index != INDEX_NONE) { Reveal(Cards[Index].State); }
		else if (Point.Y >= Top && Point.Y <= Size.Y - Bottom) { NewAction(); }
		return FReply::Handled();
	}

	FReply SDskGraph::OnMouseWheel(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (Gesture != EGesture::None || Form->GetVisibility() != EVisibility::Collapsed) { return FReply::Unhandled(); }
		Zoom(FMath::Pow(1.16f, Event.GetWheelDelta()), Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()));
		return FReply::Handled();
	}

	void SDskGraph::OnMouseCaptureLost(const FCaptureLostEvent& Event)
	{
		CancelDrag();
		SCompoundWidget::OnMouseCaptureLost(Event);
	}

	void SDskGraph::OnMouseLeave(const FPointerEvent& Event)
	{
		Hover = HoverWire = INDEX_NONE;
		Invalidate(EInvalidateWidgetReason::Paint);
		SCompoundWidget::OnMouseLeave(Event);
	}

	FReply SDskGraph::OnKeyDown(const FGeometry&, const FKeyEvent& Event)
	{
		if (Event.GetKey() == EKeys::Escape)
		{
			CancelDrag();
			CloseForm();
			return FReply::Handled().ReleaseMouseCapture();
		}
		if (Form->GetVisibility() == EVisibility::Collapsed && !Event.IsControlDown())
		{
			if (Event.GetKey() == EKeys::F) { Fit(); return FReply::Handled(); }
			if (Event.GetKey() == EKeys::Delete && !Wires.IsValidIndex(HoverWire))
			{
				ConfirmRemoveAction();
				return FReply::Handled();
			}
			if (Event.GetKey() == EKeys::Delete && Wires.IsValidIndex(HoverWire))
			{
				EditEdge(Wires[HoverWire].Id);
				bConfirm = true;
				return FReply::Handled();
			}
		}
		return FReply::Unhandled();
	}
}
