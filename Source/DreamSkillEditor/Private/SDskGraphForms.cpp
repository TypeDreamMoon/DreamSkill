// Copyright DreamMoon. All Rights Reserved.

#include "SDskGraph.h"
#include "Algo/AllOf.h"
#include "DskSlate.h"
#include "DskWorkspace.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SNullWidget.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskGraph::Toolbar()
	{
		auto Toggle = [this](bool Global, const TCHAR* Title)
		{
			return Studio::Click(SNew(SBorder).BorderImage(&Studio::Round).Padding(FMargin(9, 4))
				.BorderBackgroundColor_Lambda([this, Global]() -> FSlateColor
				{
					return bGlobal == Global ? FStyleColors::SelectInactive : FStyleColors::Recessed;
				})[Studio::Label(Title, FStyleColors::ForegroundHeader, 9, true)], [this, Global] { Mode(Global); },
				Global ? TEXT("按技能槽位显示整个技能集") : TEXT("显示当前状态、相邻节点与回放路径"));
		};
		return Studio::Surface(FStyleColors::Panel, SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Toggle(false, TEXT("当前"))]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Toggle(true, TEXT("全局"))]
			+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0)[Studio::Tool("Icons.Plus", TEXT("动作"), [this] { NewAction(); }, TEXT("添加动作节点"), FStyleColors::AccentGreen)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SComboButton).ButtonStyle(&Studio::Flat()).ContentPadding(FMargin(4, 3))
				.OnGetMenuContent(this, &SDskGraph::RouteMenu).ToolTipText(INVTEXT("查看和编辑图中所有转移"))
				.ButtonContent()[Studio::Label(TEXT("转移"))]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0)
			[
				Studio::Click(Studio::Glyph(TEXT("Source")), [this] { Reveal(Selected); }, TEXT("定位当前动作源码"), FMargin(6, 2))
			]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text_Lambda([this] { return FText::FromName(Selected); }).ColorAndOpacity(FStyleColors::AccentBlue)
					.Font(Studio::Font(9, true)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Minus", {}, [this] { Zoom(0.8f, Size * 0.5f); }, TEXT("缩小"))]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Plus", {}, [this] { Zoom(1.25f, Size * 0.5f); }, TEXT("放大"))]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool(NAME_None, TEXT("适配"), [this] { Fit(); }, TEXT("适配所有节点  F"))]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Refresh", TEXT("重排"), [this]
			{
				Positions.Remove(bGlobal ? NAME_None : Selected);
				Mode(bGlobal);
			}, TEXT("重置当前视图的节点位置"))], FMargin(6, 3));
	}

	TSharedRef<SWidget> SDskGraph::RouteMenu()
	{
		FMenuBuilder Menu(true, nullptr);
		for (const auto& Wire : Wires)
		{
			const FString Title = Wire.Name + TEXT("    ") + Cards[Wire.From].State.ToString() + TEXT(" → ") + Cards[Wire.To].State.ToString() + TEXT("    ") + Wire.Label;
			Menu.AddMenuEntry(FText::FromString(Title), FText::FromString(Wire.Hint), Icons::Get(TEXT("Graph")),
				FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this, Id = Wire.Id] { EditEdge(Id); })));
		}
		if (Wires.IsEmpty()) { Menu.AddWidget(Studio::Label(TEXT("从节点右侧端口拖出一条转移")), FText::GetEmpty()); }
		if (Document->FindAction(Selected))
		{
			Menu.AddMenuSeparator();
			Menu.AddMenuEntry(INVTEXT("删除当前动作…"), INVTEXT("入口、仍被引用或共享的动作不能删除。"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
				FUIAction(FExecuteAction::CreateSP(this, &SDskGraph::ConfirmRemoveAction)));
		}
		return Menu.MakeWidget();
	}

	TSharedRef<SWidget> SDskGraph::Field(const TCHAR* Title, TSharedPtr<SEditableTextBox>& Box,
		FString Value, TArray<FString> Choices, bool bFixed, FString Hint)
	{
		auto Row = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(52)[Studio::Label(Title, FStyleColors::Foreground, 9)]]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SAssignNew(Box, SEditableTextBox).Font(Studio::Font(9)).Text(FText::FromString(Value))
				.HintText(FText::FromString(Hint)).IsReadOnly(bFixed).SelectAllTextWhenFocused(true)
			];
		if (!Choices.IsEmpty() && !bFixed)
		{
			Row->AddSlot().AutoWidth()
			[
				SNew(SComboButton).ButtonStyle(&Studio::Flat()).ContentPadding(FMargin(4, 0))
				.OnGetMenuContent_Lambda([Input = Box, Options = MoveTemp(Choices)]
				{
					FMenuBuilder Menu(true, nullptr);
					for (const auto& Option : Options)
					{
						Menu.AddMenuEntry(Option.IsEmpty() ? INVTEXT("无") : FText::FromString(Option), {}, FSlateIcon(),
							FUIAction(FExecuteAction::CreateLambda([Input, Option] { Input->SetText(FText::FromString(Option)); })));
					}
					return Menu.MakeWidget();
				})
			];
		}
		return SNew(SBox).Padding(FMargin(4, 3))[Row];
	}

	void SDskGraph::ShowForm(FString Title, TSharedRef<SWidget> Fields)
	{
		bConfirm = false;
		SetToolTipText(FText::GetEmpty());
		auto Buttons = SNew(SHorizontalBox);
		if (Editing.IsValid())
		{
			Buttons->AddSlot().AutoWidth()[Studio::Tool("Icons.Visible", TEXT("源码"), [this]
			{
				const FGuid Route = Editing;
				CloseForm();
				Reveal(NAME_None, Route);
			}, TEXT("定位转移定义"))];
			if (!bLocked)
			{
				Buttons->AddSlot().AutoWidth()
				[
					Studio::Click(SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth()[Studio::Icon("Icons.Delete", FStyleColors::AccentRed)]
						+ SHorizontalBox::Slot().AutoWidth().Padding(5, 0)
						[SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::AccentRed)
							.Text_Lambda([this] { return bConfirm ? INVTEXT("确认删除") : INVTEXT("删除"); })],
						[this] { DeleteEdge(); }, TEXT("删除这条转移。移除覆盖时将恢复原始转移。"), FMargin(5, 4))
				];
			}
		}
		Buttons->AddSlot().FillWidth(1)[SNew(SSpacer)];
		Buttons->AddSlot().AutoWidth()[Studio::Tool(NAME_None, bLocked ? TEXT("关闭") : TEXT("取消"), [this] { CloseForm(); })];
		if (!bLocked)
		{
			Buttons->AddSlot().AutoWidth()[Studio::Surface(FStyleColors::SelectInactive,
				Studio::Tool(bRemoveAction ? "Icons.Delete" : "Icons.Check", bRemoveAction ? TEXT("确认删除动作") : bCreating ? TEXT("创建") : TEXT("应用"), [this] { Apply(); }), 0, true)];
		}
		auto Content = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(4, 0, 4, 6)[Studio::Label(Title, FStyleColors::ForegroundHeader, 11, true)]
			+ SVerticalBox::Slot().AutoHeight()[Fields]
			+ SVerticalBox::Slot().AutoHeight().Padding(4, 2)
			[
				SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Warning)
					.Text_Lambda([this] { return FText::FromString(Failure); }).AutoWrapText(true)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)[Buttons];
		FLinearColor Back = FStyleColors::Background.GetSpecifiedColor();
		Back.A = 0.54f;
		Form->SetContent(Studio::Surface(Back, SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
			[SNew(SBox).WidthOverride(494)
			[Studio::Surface(FStyleColors::Hover2, Studio::Surface(FStyleColors::Panel,
				SNew(SScrollBox) + SScrollBox::Slot().AutoSize()[Content], FMargin(12, 10), true), 1, true)]], 8));
		Form->SetVisibility(EVisibility::Visible);
	}

	void SDskGraph::NewAction()
	{
		if (!Document->Valid() || Document->Set().Slots.IsEmpty()) { Notice = TEXT("请先打开并校验技能集。"); return; }
		CloseForm();
		bCreating = true;
		TArray<FString> Slots;
		for (const auto& Item : Document->Set().Slots) { Slots.Add(Item.Key.ToString()); }
		Slots.Sort();
		FString Slot, Local;
		if (!Selected.ToString().Split(TEXT("."), &Slot, &Local)) { Slot = Slots[0]; }
		const auto* Skill = Document->Set().Slots.Find(FName(*Slot));
		FString Name = TEXT("NewAction");
		for (int32 I = 2; Skill && Skill->FindAction(FName(*Name)); ++I) { Name = TEXT("NewAction") + FString::FromInt(I); }
		ShowForm(TEXT("添加动作节点"), SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Field(TEXT("技能槽"), SlotField, Slot, Slots)]
			+ SVerticalBox::Slot().AutoHeight()[Field(TEXT("动作名"), NameField, Name)]
			+ SVerticalBox::Slot().AutoHeight()[Field(TEXT("时长"), TimeField, TEXT("600"), {}, false, TEXT("正整数，单位为毫秒"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(4, 5)[Studio::Label(TEXT("单位为毫秒。创建后可在全局图中连接新节点。"), FStyleColors::Foreground, 9)]);
	}

	void SDskGraph::EditEdge(FGuid Route, FName From, FName To)
	{
		CloseForm();
		Editing = Route;
		GraphEdit::FEdge Edge;
		TArray<FString> Triggers = {TEXT("Completed")};
		for (const auto& Pair : Document->Set().Inputs) { Triggers.AddUnique(Pair.Value.ToString()); }
		if (Route.IsValid())
		{
			if (!GraphEdit::ReadEdge(*Document, Route, Edge, Failure))
			{
				bLocked = true;
				const auto* Wire = Wires.FindByPredicate([Route](const FWire& Item) { return Item.Id == Route; });
				ShowForm(TEXT("转移详情"), Studio::Label(Wire ? Wire->Hint : FString()));
				return;
			}
		}
		else
		{
			Edge.From = From;
			Edge.To = To;
			Edge.Id = TEXT("Link");
			Edge.Priority = TEXT("Normal");
			const auto& Routes = Document->Set().Routes;
			for (int32 N = 2; Routes.ContainsByPredicate([&](const auto& R) { return R.From == From && R.Edge.Id == Edge.Id; }); ++N)
			{
				Edge.Id = FName(*(TEXT("Link") + FString::FromInt(N)));
			}
			Edge.Trigger = To == TEXT("End") || Triggers.Num() == 1 ? FName(TEXT("Completed")) : FName(*Triggers[1]);
			if (Routes.ContainsByPredicate([&](const auto& R) { return R.From == From && R.Edge.Trigger == Edge.Trigger; }))
			{
				Edge.Priority = TEXT("High");
			}
		}
		Origin = Edge.From;
		TArray<FString> Targets = {TEXT("End"), TEXT("Idle")}, Windows = {FString()};
		for (FName State : Document->States()) { Targets.AddUnique(State.ToString()); }
		for (const auto& Item : Document->Set().Routes)
		{
			Targets.AddUnique(Item.From.ToString());
			Targets.AddUnique(Item.Edge.Target.ToString());
			Triggers.AddUnique(Item.Edge.Trigger.ToString());
		}
		if (const auto* Action = Document->FindAction(Edge.From))
		{
			for (const auto& Item : Action->Windows) { Windows.Add(Item.Id.ToString()); }
		}
		auto Row = [](TSharedRef<SWidget> A, TSharedRef<SWidget> B)
		{
			return SNew(SHorizontalBox) + SHorizontalBox::Slot().FillWidth(1)[A] + SHorizontalBox::Slot().FillWidth(1)[B];
		};
		auto Fields = SNew(SVerticalBox);
		Fields->AddSlot().AutoHeight()[Row(Field(TEXT("标识"), NameField, Edge.Id.ToString(), {}, Route.IsValid()),
			Field(TEXT("目标"), Destination, Edge.To.ToString(), Targets))];
		Fields->AddSlot().AutoHeight()[Row(Field(TEXT("触发器"), Trigger, Edge.Trigger.ToString(), Triggers),
			Field(TEXT("窗口"), Window, Edge.Window.IsNone() ? FString() : Edge.Window.ToString(), Windows, false, TEXT("不限")))];
		Targets.Insert(FString(), 0);
		Fields->AddSlot().AutoHeight()[Row(Field(TEXT("优先级"), Priority, Edge.Priority.ToString(),
			{TEXT("Low"), TEXT("Normal"), TEXT("Medium"), TEXT("High"), TEXT("Critical")}),
			Field(TEXT("回退"), Fallback, Edge.Fallback.IsNone() ? FString() : Edge.Fallback.ToString(), Targets, false, TEXT("无")))];
		Fields->AddSlot().AutoHeight()[Field(TEXT("条件"), Guard, Edge.Guard, {}, false, TEXT("可选，例如 HasTag(Self, State.Ready)"))];
		ShowForm((Route.IsValid() ? TEXT("编辑转移    ·    ") : TEXT("创建转移    ·    ")) + Edge.From.ToString(), Fields);
	}

	void SDskGraph::ConfirmRemoveAction()
	{
		if (!Document->FindAction(Selected)) { return; }
		CloseForm();
		bRemoveAction = true;
		ShowForm(TEXT("删除动作    ·    ") + Selected.ToString(), SNew(STextBlock).AutoWrapText(true)
			.Text(INVTEXT("将从技能草稿移除此动作及其内部声明。请先断开关联的转移。删除后可以撤销。")));
	}

	void SDskGraph::CloseForm()
	{
		Form->SetVisibility(EVisibility::Collapsed);
		Form->SetContent(SNullWidget::NullWidget);
		Failure.Reset();
		Editing.Invalidate();
		bCreating = bConfirm = bLocked = bRemoveAction = false;
	}

	void SDskGraph::Apply()
	{
		if (bLocked || Revision != Document->Set().Fingerprint) { Failure = TEXT("请重新选择要编辑的动作或转移。"); return; }
		bConfirm = false;
		Failure.Reset();
		if (bRemoveAction)
		{
			const FName State = Selected;
			if (GraphEdit::RemoveAction(*Document, State, Failure))
			{
				for (auto& Pair : Positions) { Pair.Value.Remove(State); }
				Positions.Remove(State);
				FString Slot, Id;
				State.ToString().Split(TEXT("."), &Slot, &Id);
				const auto* Skill = Document->Set().Slots.Find(FName(*Slot));
				const FName Next = Skill ? FName(*(Slot + TEXT(".") + Skill->Entry.ToString())) : FName(TEXT("Idle"));
				Changed(Next, TEXT("已移除动作    ·    ") + State.ToString());
			}
			return;
		}
		auto Read = [&](const TSharedPtr<SEditableTextBox>& Input) -> FName
		{
			const FString Text = Input->GetText().ToString().TrimStartAndEnd();
			if (Text.Len() >= NAME_SIZE) { Failure = TEXT("名称过长，请缩短后重试。"); return NAME_None; }
			return FName(*Text);
		};
		if (bCreating)
		{
			const FName Slot = Read(SlotField);
			const FString Id = NameField->GetText().ToString().TrimStartAndEnd();
			const FString Time = TimeField->GetText().ToString().TrimStartAndEnd();
			if (Time.IsEmpty() || Time.Len() > 10 || !Algo::AllOf(Time, [](TCHAR Ch) { return FChar::IsDigit(Ch); })
				|| FCString::Atoi64(*Time) > MAX_int32) { Failure = TEXT("请输入正整数毫秒时长。"); return; }
			if (Failure.IsEmpty() && GraphEdit::AddAction(*Document, Slot, Id, FCString::Atoi(*Time), Failure))
			{
				bGlobal = true;
				Changed(FName(*(Slot.ToString() + TEXT(".") + Id)), TEXT("动作已添加，可从其他节点拖入连线。"));
			}
			return;
		}
		GraphEdit::FEdge Edge;
		Edge.From = Origin;
		Edge.Id = Read(NameField);
		Edge.To = Read(Destination);
		Edge.Trigger = Read(Trigger);
		Edge.Window = Read(Window);
		Edge.Priority = Read(Priority);
		Edge.Fallback = Read(Fallback);
		Edge.Guard = Guard->GetText().ToString().TrimStartAndEnd();
		if (Failure.IsEmpty() && GraphEdit::WriteEdge(*Document, Editing, Edge, Failure))
		{
			Changed(Origin, TEXT("转移已写入草稿    ·    ") + Edge.Id.ToString());
		}
	}

	void SDskGraph::DeleteEdge()
	{
		if (bLocked || !Editing.IsValid()) { return; }
		if (!bConfirm) { bConfirm = true; Failure = TEXT("再次点击确认删除。可用 Ctrl+Z 撤销。"); return; }
		if (GraphEdit::RemoveEdge(*Document, Editing, Failure)) { Changed(Origin, TEXT("已移除转移定义。")); }
	}

	void SDskGraph::Changed(FName State, FString Message)
	{
		CloseForm();
		Populate(State);
		if (OnChanged) { OnChanged(State); }
		Notice = MoveTemp(Message);
	}
}
