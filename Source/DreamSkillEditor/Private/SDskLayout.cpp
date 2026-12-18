// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskSlate.h"
#include "DskSkillWizard.h"
#include "DskSourceText.h"
#include "DskLivePreview.h"
#include "SDskPreview.h"
#include "SDskReplay.h"
#include "Interfaces/IPluginManager.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SComboButton.h"

namespace UE::DreamSkill::Editor
{
	void SDskWorkspace::CheckSet()
	{
		if (Document->Root().IsEmpty()) { return; }
		Document->Validate();
		Refresh();
		if (Document->Diagnostics().Num())
		{
			const auto& Issue = Document->Diagnostics()[0];
			Reveal(Issue.File, Issue.Diagnostic.Span.Line, Issue.Diagnostic.Span.Column);
		}
	}

	void SDskWorkspace::NewSkill(bool Append)
	{
		FString SetPath;
		FName State;
		if (!ShowSkillWizard(*Document, Append, SetPath, State) || !Open(SetPath)) { return; }
		Visit(State);
		FString Slot, Action;
		if (State.ToString().Split(TEXT("."), &Slot, &Action))
		{
			Replay->LoadExample(FName(*(TEXT("IA_") + Slot)));
		}
		Status = TEXT("已创建并校验  ") + State.ToString() + TEXT("    ·    在输入回放中运行新技能");
	}

	void SDskWorkspace::OpenExample()
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (Plugin && ConfirmDiscard() && Open(Plugin->GetBaseDir() / TEXT("Examples/Training/Training.dsks")))
		{
			FocusPane(EPane::Replay);
			Replay->RunExample();
		}
	}

	TSharedRef<SWidget> SDskWorkspace::HeaderBar()
	{
		return Studio::Surface(FStyleColors::Panel, SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(2, 0, 8, 0).VAlign(VAlign_Center)[Studio::Icon("Icons.EditHierarchy", FStyleColors::AccentBlue, 21)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Studio::Label(TEXT("DreamSkill"), FStyleColors::ForegroundHeader, 13, true)]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(14, 0)
			[
				SNew(STextBlock).Font(Studio::Font(11, true)).ColorAndOpacity(FStyleColors::AccentBlue)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text_Lambda([this] { return Document->Valid() ? FText::FromString(Document->Set().SetId.ToString() + TEXT("     /     ") + Selected.ToString()) : FText::GetEmpty(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)
			[
				SNew(SComboButton).ButtonStyle(&Studio::Flat()).OnGetMenuContent(this, &SDskWorkspace::WindowMenu)
					.IsEnabled_Lambda([this] { return bPanesReady; }).ButtonContent()[Studio::Label(TEXT("窗口"))]
			]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Plus", TEXT("新建技能集"), [this] { NewSkill(false); })]
			+ SHorizontalBox::Slot().AutoWidth()
			[SNew(SBox).IsEnabled_Lambda([this] { return Document->Valid(); })
				[Studio::Tool("Icons.AddCircle", TEXT("添加技能"), [this] { NewSkill(true); }, TEXT("添加到当前技能集并配置路由与输入"))]]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.FolderOpen", TEXT("打开"), [this] { Browse(); }, TEXT("打开技能集  Ctrl+O"))]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).IsEnabled_Lambda([this] { return Document->Dirty(Document->Current()); })
				[Studio::Tool("Icons.Save", TEXT("保存"), [this] { Save(); }, TEXT("保存当前源文件  Ctrl+S"))]
			]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Rotate90CounterClockwise", {}, [this] { if (Document->Undo()) { Refresh(); } }, TEXT("撤销源码修改  Ctrl+Z"))]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Rotate90Clockwise", {}, [this] { if (Document->Undo(true)) { Refresh(); } }, TEXT("重做  Ctrl+Y"))]
			+ SHorizontalBox::Slot().AutoWidth().Padding(10, 0)
			[Studio::Tool("Icons.Check", TEXT("校验"), [this] { CheckSet(); }, TEXT("校验整个技能集  Ctrl+Enter"), FStyleColors::AccentBlue)]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).IsEnabled_Lambda([this] { return Document->Valid(); })
				[Studio::Surface(FStyleColors::Primary, Studio::Tool("Icons.Play", TEXT("应用到 PIE"),
					[this] { if (Document->Valid()) { ApplyToPIE(Document->Set(), Status); } },
					TEXT("将草稿应用到独立 PIE 的选定角色，回到空闲状态时换版。不会保存文件。"), FStyleColors::ForegroundHover), 0, true)]
			], FMargin(12, 7));
	}

	TSharedRef<SWidget> SDskWorkspace::Welcome()
	{
		return SNew(SBox).VAlign(VAlign_Center).HAlign(HAlign_Center)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Studio::Icon("Icons.EditHierarchy", FStyleColors::AccentBlue, 38)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 18, 0, 6)[Studio::Label(TEXT("技能工作区"), FStyleColors::ForegroundHeader, 21, true)]
			+ SVerticalBox::Slot().AutoHeight()[Studio::Label(TEXT("创建或打开 .dsks 技能集，编排动作、调整窗口并回放输入。"), FStyleColors::Foreground, 11)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 24, 0, 0)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 12, 0)[Studio::Surface(FStyleColors::Primary, Studio::Tool("Icons.Plus", TEXT("新建技能集"), [this] { NewSkill(false); }, {}, FStyleColors::ForegroundHover), 4, true)]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Surface(FStyleColors::SelectParent, Studio::Tool("Icons.FolderOpen", TEXT("打开技能集"), [this] { Browse(); }, TEXT("Ctrl+O"), FStyleColors::AccentBlue), 4, true)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(12, 0, 0, 0)[Studio::Surface(FStyleColors::Header, Studio::Tool("Icons.Play", TEXT("打开两段连招示例"), [this] { OpenExample(); }), 4, true)]
			]
		];
	}

	TSharedRef<SWidget> SDskWorkspace::SourcePane()
	{
		return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			Studio::Surface(FStyleColors::Header, SNew(STextBlock).Font(Studio::Font(10)).ColorAndOpacity(FStyleColors::AccentBlue)
			.Text_Lambda([this] { return FText::FromString(FString::Printf(TEXT("%s%s      /      行 %d"),
				*Document->Current(), Document->Dirty(Document->Current()) ? TEXT(" *") : TEXT(""), Caret)); }), FMargin(12, 5))
		]
		+ SVerticalBox::Slot().FillHeight(1)
		[
			SAssignNew(Source, SMultiLineEditableTextBox).Font(FCoreStyle::GetDefaultFontStyle("Mono", 10))
			.Marshaller(MakeShared<FSourceText>()).AutoWrapText(true).Padding(10)
			.IsReadOnly_Lambda([this] { return Document->Current().IsEmpty(); })
			.OnTextChanged_Lambda([this](const FText& Text)
			{
				if (bUpdating) { return; }
				Document->Edit(Text.ToString(), true);
				Refresh(true);
			})
			.OnCursorMoved_Lambda([this](const FTextLocation& At) { if (!bUpdating) { FollowLine(At.GetLineIndex() + 1); } })
		];
	}
}
