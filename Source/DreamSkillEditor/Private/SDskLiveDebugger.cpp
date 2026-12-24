// Copyright DreamMoon. All Rights Reserved.

#include "SDskLiveDebugger.h"
#include "DskLiveCapture.h"
#include "DskSlate.h"
#include "SDskReplay.h"
#include "Engine/World.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameFramework/Actor.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"

namespace UE::DreamSkill::Editor
{
	void SDskLiveDebugger::Construct(const FArguments& Args)
	{
		Capture = MakeShared<FLiveCapture>();
		Document = Args._Workspace;
		ChildSlot
		[
			Studio::Surface(FStyleColors::Panel, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SComboButton).OnGetMenuContent(this, &SDskLiveDebugger::Picker)
				.ButtonContent()
				[
					SNew(STextBlock).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text_Lambda([this]
					{
						if (Capture->Label().IsEmpty()) { return INVTEXT("选择 PIE 角色与技能组件"); }
						const FString Status = !Capture->Connected() ? TEXT("离线") : Capture->Frozen() ? TEXT("冻结") : TEXT("记录中");
						return FText::FromString(Status + TEXT("   ·   ") + Capture->Label());
					})
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
			[
				SNew(SWrapBox).UseAllottedSize(true)
				+ SWrapBox::Slot()
				[
					Studio::Click(SNew(STextBlock).Text_Lambda([this]
					{
						return Capture->Frozen() ? INVTEXT("继续") : INVTEXT("冻结");
					}), [this] { Capture->Freeze(!Capture->Frozen()); }, TEXT("冻结此面板的采集，游戏继续运行"), FMargin(8, 5))
				]
				+ SWrapBox::Slot()[Studio::Tool("Icons.Save", TEXT("导出"), [this]
				{
					FString Path;
					if (Capture->Export(Path)) { Show(TEXT("已保存  ") + Path); }
					else { Show(TEXT("没有记录或无法写入 Saved/DreamSkill/Captures")); }
				}, TEXT("包含状态、事件与路由输入脚本的本地 JSON"))]
				+ SWrapBox::Slot()[Studio::Tool("Icons.Play", TEXT("模拟输入"), [this] { Replay(); },
					TEXT("按采集的路由轮次模拟。可从下方复制到「回放」。不还原战场、项目后端或自定义条件。"))]
				+ SWrapBox::Slot()[Studio::Tool(NAME_None, TEXT("清空"), [this] { Capture->Clear(); Show({}); Refresh(); },
					TEXT("清空内存记录，不删除已导出的文件"))]
			]
			+ SVerticalBox::Slot().AutoHeight().MaxHeight(150)
			[
				SNew(SScrollBox)
				+ SScrollBox::Slot()
				[
					SNew(STextBlock).Font(Studio::Font(9)).AutoWrapText(true).Text_Lambda([this]
					{
						if (!Capture->Readout().IsEmpty()) { return FText::FromString(Capture->Readout()); }
						return INVTEXT("在 PIE 中选择已装备的权威角色。切换组件会开始新记录，结束 PIE 后仍可导出。");
					})
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)
			[
				SNew(SSearchBox).HintText(INVTEXT("搜索动作、命中、输入、拒绝原因或源码行"))
				.OnTextChanged_Lambda([this](const FText& Text) { Filter = Text.ToString(); Refresh(); })
			]
			+ SVerticalBox::Slot().FillHeight(1)
			[
				SAssignNew(HistoryList, SListView<FItem>).ListItemsSource(&Rows)
				.SelectionMode(ESelectionMode::Single).OnGenerateRow(this, &SDskLiveDebugger::Row)
				.OnSelectionChanged_Lambda([this](FItem Item, ESelectInfo::Type)
				{
					if (Item) { Show(Item->Line()); }
				})
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).AutoWrapText(true).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::AccentBlue)
				.Text_Lambda([this] { return FText::FromString(Simulation); })
			]
			+ SVerticalBox::Slot().FillHeight(.42f).Padding(0, 4)
			[
				SAssignNew(Detail, SMultiLineEditableTextBox).IsReadOnly(true).AutoWrapText(true)
				.Font(FCoreStyle::GetDefaultFontStyle("Mono", 9)).Padding(6)
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).Font(Studio::Font(9)).Text_Lambda([this]
				{
					return FText::FromString(FString::Printf(TEXT("%d / %d  ·  最近 512 条  ·  游戏时间 / 动作时间 (ms)"),
						Rows.Num(), Capture->History().Num()));
				})
			], 8)
		];
	}

	TSharedRef<SWidget> SDskLiveDebugger::Picker()
	{
		FMenuBuilder Menu(true, nullptr);
		const auto Choices = FLiveCapture::Choices();
		if (Choices.IsEmpty())
		{
			Menu.AddWidget(Studio::Label(TEXT("当前没有可调试的 PIE 权威组件")), FText::GetEmpty());
		}
		for (auto Host : Choices)
		{
			const FString Caption = FString::Printf(TEXT("%s  ·  %s  /  %s  ·  %s"), *Host->GetWorld()->GetName(),
				*Host->GetOwner()->GetName(), *Host->GetName(), *Host->DebugSet().ToString());
			Menu.AddMenuEntry(FText::FromString(Caption), FText::FromString(Host->GetPathName()), FSlateIcon(),
				FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this, Host]
				{
					if (Capture->Attach(Host.Get())) { Show(TEXT("已开始采集，选择记录查看详情。")); Refresh(); }
					else { Show(TEXT("组件已失效，请重新选择。")); }
				})));
		}
		return Menu.MakeWidget();
	}

	void SDskLiveDebugger::Show(FString Text)
	{
		Simulation.Reset();
		Detail->SetText(FText::FromString(Text));
	}

	void SDskLiveDebugger::Replay()
	{
		const auto Script = Capture->Replay();
		if (Script.IsEmpty()) { Show(TEXT("没有路由轮次。直接施放或项目输入可查看事件记录。")); return; }
		Show(Script);
		FString Status = TEXT("仅导出路由输入。打开相同版本的技能集可模拟。");
		if (const auto Workspace = Document.Pin(); Workspace && Workspace->Valid()
			&& Workspace->Set().Fingerprint == Capture->Fingerprint())
		{
			TArray<FDreamSkillSimFrame> Frames;
			FString Error;
			if (RunInputs(*Workspace, Script, Frames, Error) && !Frames.IsEmpty())
			{
				Status = FString::Printf(TEXT("仅模拟路由输入  ·  %d 轮  ·  %s  ·  结束于 %lld ms"),
					Frames.Num(), *Frames.Last().State.ToString(), Frames.Last().Now);
			}
			else { Status = TEXT("无法模拟  ·  ") + Error; }
		}
		Simulation = Status + TEXT("  ·  输入按提交轮次对齐，未回滚实战或重建世界。");
	}

	TSharedRef<ITableRow> SDskLiveDebugger::Row(FItem Item, const TSharedRef<STableViewBase>& Owner)
	{
		const auto Caption = Item->Line().Replace(TEXT("\n"), TEXT("  "));
		return SNew(STableRow<FItem>, Owner).Padding(FMargin(4, 3))
			[Studio::Label(Caption, Item->bWarning ? FStyleColors::Warning : FStyleColors::Foreground, 9)];
	}

	void SDskLiveDebugger::Refresh()
	{
		Seen = Capture->Serial();
		Rows.Reset();
		const auto& History = Capture->History();
		for (int32 Index = History.Num() - 1; Index >= 0; --Index)
		{
			if (Filter.IsEmpty() || History[Index].Line().Contains(Filter)) { Rows.Add(MakeShared<FLiveEvent>(History[Index])); }
		}
		HistoryList->RequestListRefresh();
	}

	void SDskLiveDebugger::Tick(const FGeometry& Geo, double Now, float Delta)
	{
		SCompoundWidget::Tick(Geo, Now, Delta);
		if (Now < NextPoll) { return; }
		NextPoll = Now + .1;
		Capture->Poll();
		if (Capture->Serial() != Seen) { Refresh(); }
	}
}
