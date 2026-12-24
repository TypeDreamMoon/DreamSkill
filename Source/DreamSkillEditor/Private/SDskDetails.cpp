// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskSlate.h"
#include "SDskSkillProperties.h"
#include "Misc/MessageDialog.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "SDskPreview.h"
#include "SDskPair.h"
#include "SDskTimeline.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskWorkspace::InspectorPane()
	{
		auto Page = [this](bool Skill)
		{
			return Studio::Click(SNew(STextBlock).Font(Studio::Font(9, true))
				.ColorAndOpacity_Lambda([this, Skill] { return bSkillSheet == Skill ? FStyleColors::AccentBlue : FStyleColors::Foreground; })
				.Text_Lambda([this, Skill]
				{
					return Skill ? (PendingProperties() ? INVTEXT("技能属性 *") : INVTEXT("技能属性")) : INVTEXT("动作与片段");
				}), [this, Skill] { InspectSkill(Skill); }, {}, FMargin(9, 5));
		};
		return Studio::Surface(FStyleColors::Panel, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				Studio::Surface(FStyleColors::Header, SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()[Page(false)]
					+ SHorizontalBox::Slot().AutoWidth()[Page(true)]
					+ SHorizontalBox::Slot().FillWidth(1)[SNew(SBox)]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SBox).Visibility_Lambda([this] { return bSkillSheet && PendingProperties() ? EVisibility::Visible : EVisibility::Collapsed; })
						[Studio::Tool("Icons.Refresh", TEXT("重载"), [this]
						{
							if (FMessageDialog::Open(EAppMsgType::YesNo, INVTEXT("放弃尚未应用的属性输入，重新读取当前动作？")) != EAppReturnType::Yes) { return; }
							Properties.Reset();
							UpdateProperties();
						}, TEXT("放弃表单中的未应用输入，重读当前动作。"))]
					], FMargin(3, 2))
			]
			+ SVerticalBox::Slot().FillHeight(1).Padding(9, 6)
			[
				SNew(SWidgetSwitcher).WidgetIndex_Lambda([this] { return bSkillSheet ? 1 : 0; })
				+ SWidgetSwitcher::Slot()[SAssignNew(Details, SScrollBox)]
				+ SWidgetSwitcher::Slot()[SAssignNew(PropertyScroll, SScrollBox)]
			]);
	}

	bool SDskWorkspace::PendingProperties() const
	{
		return Properties && Properties->HasPending();
	}

	void SDskWorkspace::InspectSkill(bool Enable)
	{
		bSkillSheet = Enable;
		if (Enable) { UpdateProperties(); }
		FocusPane(EPane::Details);
	}

	void SDskWorkspace::UpdateProperties()
	{
		if (!bSkillSheet || !PropertyScroll || PendingProperties()) { return; }
		if (Properties && PropertyState == Selected && Document->Set().Fingerprint == PropertyVersion) { return; }
		PropertyState = Selected;
		PropertyVersion = Document->Set().Fingerprint;
		PropertyScroll->ClearChildren();
		PropertyScroll->ScrollToStart();
		PropertyScroll->AddSlot().Padding(2, 0, 2, 4)
		[
			SNew(STextBlock).Font(Studio::Font(10, true)).ColorAndOpacity(FStyleColors::ForegroundHeader)
				.Text_Lambda([this]
				{
					return FText::FromString(PropertyState.ToString() +
						(Selected == PropertyState ? TEXT("") : TEXT("    ·    已保留此动作的未应用输入")));
				}).AutoWrapText(true)
		];
		PropertyScroll->AddSlot()
		[
			SAssignNew(Properties, SDskSkillProperties).Document(Document).State(PropertyState)
			.OnApplied_Lambda([this]
			{
				Selected = PropertyState;
				Properties.Reset();
				Refresh();
				Status = TEXT("已校验并应用技能属性    ·    Ctrl+Z 撤销    ·    Ctrl+S 保存");
			})
			.OnReveal_Lambda([this](FString File, int32 Line, int32 Column) { Reveal(File, Line, Column); })
		];
	}

	void SDskWorkspace::EditTiming(FGuid Id, int32 Start, int32 End)
	{
		if (!Timeline->AllowsClip(Id)) { Status = TEXT("请先显示并解锁片段所在的轨道组。"); return; }
		FString Error;
		if (!Document->MoveClip(Id, Start, End, Error)) { Status = Error; return; }
		Refresh();
		Pick(Id);
	}

	void SDskWorkspace::BuildDetails()
	{
		UpdateProperties();
		Preview->Shapes->Select(*Document, Timeline->GetSelection().Num() > 1 ? FGuid() : Clip);
		Preview->InvalidateShape();
		Details->ClearChildren();
		Details->ScrollToStart();
		const auto* Action = Document->FindAction(Selected);
		if (!Action)
		{
			Details->AddSlot()[Studio::Label(TEXT("请选择动作或查看状态图"), FStyleColors::Foreground)];
			return;
		}
		const auto* Item = Action->Clips.FindByPredicate([this](const auto& Value) { return Value.StableId == Clip; });
		const auto* Site = Document->Set().ClipSources.Find(Clip);
		const auto Accent = Item ? Studio::Tint(Item->Track) : FStyleColors::AccentBlue;
		auto Field = [this](FString Key, TSharedRef<SWidget> Widget)
		{
			Details->AddSlot().Padding(0, 4)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[SNew(SBox).WidthOverride(77)[Studio::Label(Key, FStyleColors::Foreground, 9)]]
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Widget]
			];
		};
		Details->AddSlot().Padding(0, 2, 0, 6)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Studio::Label(Selected.ToString(), FStyleColors::ForegroundHeader, 14, true)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[Studio::Surface(FStyleColors::Header, Studio::Label(FString::Printf(TEXT("%d ms"), Action->DurationMs), FStyleColors::Foreground, 9), FMargin(7, 3), true)]
		];
		const int32 Count = Timeline->GetSelection().Num();
		if (Count > 1)
		{
			Details->AddSlot().Padding(0, 4)[Studio::Label(FString::Printf(TEXT("已选 %d 个片段"), Count), FStyleColors::AccentBlue, 11, true)];
			Details->AddSlot().Padding(0, 4)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Duplicate", TEXT("复制"), [this] { TimelineCommand(EClipCommand::Copy); })]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Plus", TEXT("粘贴"), [this] { TimelineCommand(EClipCommand::Paste); })]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Delete", TEXT("删除"), [this] { TimelineCommand(EClipCommand::Remove); })]
			];
			Details->AddSlot().Padding(0, 6)[SNew(STextBlock).AutoWrapText(true).Font(Studio::Font(9))
				.Text(INVTEXT("拖动已选片段可一起移动。复制后点标尺定位，再按 Ctrl+V 粘贴。Esc 清空选择。"))];
			for (const auto& Row : Action->Clips)
			{
				if (!Timeline->GetSelection().Contains(Row.StableId)) { continue; }
				Details->AddSlot().Padding(0, 3)
				[
					Studio::Click(SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 8, 0)[Studio::Glyph(Icons::Track(Row.Track), Studio::Tint(Row.Track))]
						+ SHorizontalBox::Slot().FillWidth(1)[Studio::Label(Row.Arguments, FStyleColors::ForegroundHeader, 9)]
						+ SHorizontalBox::Slot().AutoWidth()[Studio::Label(FString::FromInt(Row.StartMs) + TEXT(" ms"), FStyleColors::Foreground, 9)],
						[this, Id = Row.StableId] { Timeline->SetSelection({Id}); Pick(Id); }, Row.Arguments, FMargin(4, 3))
				];
			}
			return;
		}
		if (Item && Site)
		{
			Details->AddSlot()[Preview->Shapes->Controls(Document, [this, Id = Clip](FString Error)
			{
				if (!Error.IsEmpty()) { Status = Error; return; }
				Refresh();
				Pick(Id);
			}, [this] { Preview->InvalidateShape(); })];
			if (Item->Track == TEXT("anim") || Item->Track == TEXT("vfx") || Item->Track == TEXT("audio"))
			{
				Details->AddSlot()[Studio::Tool("Icons.Link", TEXT("预览资源绑定"), [this] { FocusPane(EPane::Bindings); })];
			}
			Details->AddSlot().Padding(0, 0, 0, 4)
			[
				Studio::Surface(FStyleColors::Header, SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[Studio::Label(Item->Track.ToString() + TEXT("   /   ") + Item->Verb.ToString(), Accent, 10, true)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)
					[SNew(STextBlock).Text(FText::FromString(Item->Arguments)).ColorAndOpacity(FStyleColors::ForegroundHeader).AutoWrapText(true)], 9, true)
			];
			const bool bEditable = Site->DefinitionFile.IsEmpty();
			TSharedPtr<SEditableTextBox> Start, End;
			auto Time = [&](FString Key, int32 Ms, const FString& Expression, TSharedPtr<SEditableTextBox>& Box)
			{
				Field(Key, SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1)
					[SAssignNew(Box, SEditableTextBox).Text(FText::AsNumber(Ms, &FNumberFormattingOptions::DefaultNoGrouping()))
						.IsReadOnly(!bEditable).SelectAllTextWhenFocused(true).Padding(FMargin(7, 4))]
					+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(8, 0, 0, 0)[Studio::Label(Expression, FStyleColors::Foreground, 9)]);
			};
			Time(TEXT("开始  ms"), Item->StartMs, Site->Start, Start);
			if (Item->EndMs >= 0) { Time(TEXT("结束  ms"), Item->EndMs, Site->End, End); }
			Details->AddSlot().Padding(0, 5)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					Studio::Surface(FStyleColors::SelectParent, Studio::Tool(bEditable ? "Icons.Check" : "Icons.Link",
						bEditable ? TEXT("更新时间") : TEXT("共享定义"), [this, Start, End, bEditable, Id = Clip]
						{
							if (!bEditable) { Pick(Id, true); return; }
							int32 A = 0, B = INDEX_NONE;
							auto Parse = [](TSharedPtr<SEditableTextBox> Input, int32& Value)
							{
								const FString Raw = Input->GetText().ToString().TrimStartAndEnd();
								return LexTryParseString(Value, *Raw) && Value >= 0 && FString::FromInt(Value) == Raw;
							};
							if (!Parse(Start, A) || (End && !Parse(End, B))) { Status = TEXT("时间须为非负整数毫秒"); return; }
							EditTiming(Id, A, B);
						}, {}, FStyleColors::AccentBlue), 0, true)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)
				[Studio::Tool("Icons.C++", TEXT("查看源码"), [this, File = Site->File, Line = Site->Site.Line] { Reveal(File, Line); })]
			];
			Details->AddSlot().Padding(0, 2)[Studio::Tool("Icons.ArrowLeft", TEXT("返回动作属性"), [this] { Select(Selected, PositionMs); })];
			Field(TEXT("源位置"), Studio::Label(FString::Printf(TEXT("%s   ·   %d"), *Site->File, Site->Site.Line), FStyleColors::AccentBlue, 9));
			return;
		}
		if (Action->CameraRig.bEnabled)
		{
			Details->AddSlot().Padding(0, 3)[Studio::Tool("Icons.Edit", TEXT("编辑摄影机轨迹与曲线"),
				[this] { FocusPane(EPane::Preview); FocusPane(EPane::Rig); }, {}, FStyleColors::AccentBlue)];
		}
		if (Action->Pair.bEnabled)
		{
			Details->AddSlot()[Paired->Inspector([this] { FocusPane(EPane::Pair); })];
		}
		if (Action->View.bEnabled)
		{
			Details->AddSlot().Padding(0, 4)[Preview->ViewInspector([this](int32 At)
			{
				bPlaying = false;
				FocusPane(EPane::Preview);
				Seek(At);
			}, [this] { InspectSkill(true); })];
		}
		Field(TEXT("当前时间"), SNew(STextBlock).ColorAndOpacity(FStyleColors::AccentBlue)
			.Text_Lambda([this] { return FText::FromString(FString::Printf(TEXT("%d ms"), PositionMs)); }));
		if (Preview->Shots().Markers().Num())
		{
			Details->AddSlot().Padding(0, 6)[Studio::Label(TEXT("镜头轨道   /   DreamStage"), FStyleColors::AccentBlue, 10, true)];
			for (const auto& Shot : Preview->Shots().Markers())
			{
				Details->AddSlot().Padding(0, 1)
				[
					Studio::Surface(FStyleColors::Header, SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1)
					[
						Studio::Click(SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().FillWidth(1)[Studio::Label(Shot.Label, FStyleColors::ForegroundHeader, 9)]
							+ SHorizontalBox::Slot().AutoWidth()[Studio::Label(FString::FromInt(Shot.StartMs) + TEXT(" ms"), FStyleColors::Foreground, 9)],
							[this, Shot] { Timeline->OnShot(Shot); }, TEXT("跳到镜头并开启跟随"), FMargin(7, 4))
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[Studio::Tool("Icons.C++", {}, [this, Shot] { Reveal(Shot.SourceFile, Shot.SourceLine); }, Shot.SourceFile)], 0, true)
				];
			}
		}
		if (!Action->View.bEnabled) { Field(TEXT("时间标记"), Studio::Label(FString::FromInt(Action->Markers.Num()))); }
		TMap<FName, int32> Pins = Action->Markers;
		if (Action->View.bEnabled) { Pins.Reset(); } // Already linked inside the viewer inspector.
		Pins.ValueSort([](int32 A, int32 B) { return A < B; });
		for (const auto& Pair : Pins)
		{
			Details->AddSlot().Padding(0, 1)
			[
				Studio::Surface(FStyleColors::Header, Studio::Click(SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1)[Studio::Label(Pair.Key.ToString(), FStyleColors::AccentOrange)]
					+ SHorizontalBox::Slot().AutoWidth()[Studio::Label(FString::Printf(TEXT("%d ms"), Pair.Value), FStyleColors::Foreground, 9)],
					[this, Ms = Pair.Value] { bPlaying = false; Seek(Ms); }, TEXT("跳到标记"), FMargin(9, 5)), 0, true)
			];
		}
		Details->AddSlot().Padding(0, 12, 0, 4)[Studio::Label(TEXT("动作片段"), FStyleColors::Foreground, 9, true)];
		for (const auto& Event : Action->Clips)
		{
			Details->AddSlot()
			[
				Studio::Click(SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
					[Studio::Glyph(Icons::Track(Event.Track), Studio::Tint(Event.Track), 14)]
					+ SHorizontalBox::Slot().FillWidth(1)[Studio::Label(Event.Arguments.IsEmpty() ? Event.Verb.ToString() : Event.Arguments, FStyleColors::ForegroundHeader, 9)]
					+ SHorizontalBox::Slot().AutoWidth()[Studio::Label(FString::Printf(TEXT("%d ms"), Event.StartMs), FStyleColors::Foreground, 9)],
					[this, Id = Event.StableId] { Pick(Id); }, Event.Arguments, FMargin(5, 4))
			];
		}
	}
}
