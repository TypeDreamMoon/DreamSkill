// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskSlate.h"
#include "DskSkillWizard.h"
#include "SDskDiagnostics.h"
#include "NiagaraSystem.h"
#include "Misc/PackageName.h"
#include "DskSourceText.h"
#include "DskLivePreview.h"
#include "SDskPreview.h"
#include "SDskPair.h"
#include "SDskTimeline.h"
#include "SDskRegisteredTracks.h"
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
		if (Diagnostics) { Diagnostics->Refresh(); }
		if (Document->Diagnostics().Num())
		{
			const auto& Issue = Document->Diagnostics()[0];
			Reveal(Issue.File, Issue.Diagnostic.Span.Line, Issue.Diagnostic.Span.Column);
			FocusPane(EPane::Diagnostics);
		}
	}

	void SDskWorkspace::NewSkill(bool Append)
	{
		FString SetPath;
		FName State;
		if (Registered->Pending()) { Status = TEXT("请先应用或重载注册轨道属性。"); FocusPane(EPane::Registered); return; }
		if (PendingProperties()) { Status = TEXT("请先应用或重载待处理的技能属性。"); InspectSkill(true); return; }
		if (!ShowSkillWizard(*Document, Append, SetPath, State) || !Open(SetPath)) { return; }
		Visit(State);
		FString Slot, Action;
		if (State.ToString().Split(TEXT("."), &Slot, &Action))
		{
			Replay->LoadExample(FName(*(TEXT("IA_") + Slot)));
		}
		Status = TEXT("已创建并校验  ") + State.ToString() + TEXT("    ·    在输入回放中运行新技能");
	}

	bool SDskWorkspace::OpenStarfall()
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (!Plugin || !ConfirmDiscard() || !Open(Plugin->GetBaseDir() / TEXT("Examples/Starfall/Starfall.dsks"))) { return false; }
		const auto* Action = Document->FindAction(TEXT("Ultimate.Cast"));
		if (!Action || !Action->View.bEnabled) { Status = TEXT("请检查星海终焉示例的观看者声明。"); return false; }
		Select(TEXT("Ultimate.Cast"), Action->Markers.FindRef(TEXT("Charge")));
		FocusPane(EPane::Skills);
		FocusPane(EPane::Details);
		FocusPane(EPane::Timeline);
		FocusPane(EPane::Preview);
		const bool bBound = Preview->LoadMannequin();
		Preview->SetViewPolicy(EDreamSkillViewPolicy::Authored);
		Status = bBound ? TEXT("星海终焉    ·    在相同时间切换观看策略，或点击同步标记。预览不扣费、不结算命中。")
			: TEXT("请在角色预览中选择可用的骨骼网格与动画序列。");
		return bBound;
	}

	bool SDskWorkspace::OpenPaired()
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (!Plugin || !ConfirmDiscard() || !Open(Plugin->GetBaseDir() / TEXT("Examples/Paired/Paired.dsks"))) { return false; }
		const auto* Action = Document->FindAction(TEXT("Moon.PairUp"));
		if (!Action || !Action->Pair.bEnabled) { return false; }
		for (FName Name : { FName(TEXT("Moon")), FName(TEXT("Chase")), FName(TEXT("Rescue")) }) { Expanded.Add(Name); }
		Select(TEXT("Moon.PairUp"), Action->Markers.FindRef(TEXT("Commit")));
		FocusPane(EPane::Skills);
		FocusPane(EPane::Timeline);
		FocusPane(EPane::Details);
		FocusPane(EPane::Pair);
		Status = TEXT("双人交互    ·    点击角色轨道标题固定单方姿态，拖动标尺检查另一方。");
		return Paired->LoadExample();
	}

	bool SDskWorkspace::OpenMinimal()
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (!Plugin || !ConfirmDiscard() || !Open(Plugin->GetBaseDir() / TEXT("Examples/Minimal/Minimal.dsks"))
			|| !Document->FindAction(TEXT("Unlock.Open"))) { return false; }
		Select(TEXT("Unlock.Open"), 0);
		FocusPane(EPane::Skills);
		FocusPane(EPane::Details);
		FocusPane(EPane::Roles);
		Status = TEXT("机关与护盾    ·    点击角色定位声明，选择 Ward.Protect 查看被动护盾。");
		return true;
	}

	bool SDskWorkspace::OpenLayered()
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (!Plugin || !ConfirmDiscard() || !Open(Plugin->GetBaseDir() / TEXT("Examples/Layered/Layered.dsks"))) { return false; }
		const auto* Action = Document->FindAction(Selected);
		if (!Action || !Document->Valid()) { return false; }
		FocusPane(EPane::Timeline);
		FocusPane(EPane::Preview);
		const bool bMesh = Preview->LoadMannequin();
		const FString SystemPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/RadialBurst"));
		auto* Burst = FPackageName::DoesPackageExist(SystemPath)
			? LoadObject<UNiagaraSystem>(nullptr, *(SystemPath + TEXT(".RadialBurst"))) : nullptr;
		bool bBound = false;
		FGuid Hit;
		for (const auto& Item : Action->Clips)
		{
			if (Item.Track == TEXT("vfx") && Burst) { bBound = Preview->BindAsset(Item.StableId, Burst, Status); }
			if (Item.Track == TEXT("hit")) { Hit = Item.StableId; }
		}
		if (Hit.IsValid()) { Pick(Hit); }
		Status = bMesh && bBound ? TEXT("分层打击    ·    选择命中片段后按住 Shift 左右拖动视口，可缩放判定范围。")
			: TEXT("本机模板不全，可在角色预览与资源面板手动绑定动作和特效。");
		return bMesh && bBound && Hit.IsValid();
	}

	void SDskWorkspace::OpenDuel()
	{
		if (!OpenLayered()) { return; }
		Clip.Invalidate();
		Timeline->SetSelection({});
		BuildDetails();
		Preview->UpdatePartners(2, true);
		FocusPane(EPane::Duel);
		Seek(505);
		Status = TEXT("对战预览    ·    调整距离对比命中与挥空，或拖动标尺查看受击前后");
	}

	void SDskWorkspace::OpenExample()
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (Plugin && ConfirmDiscard() && Open(Plugin->GetBaseDir() / TEXT("Examples/Training/Training.dsks")))
		{
			FocusPane(EPane::Timeline);
			FocusPane(EPane::Preview);
			Replay->RunExample();
		}
	}

	TSharedRef<SWidget> SDskWorkspace::HeaderBar()
	{
		return Studio::Surface(FStyleColors::Panel, SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(2, 0, 8, 0).VAlign(VAlign_Center)[Studio::Glyph("DreamSkill", FStyleColors::AccentBlue, 21)]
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
			+ SHorizontalBox::Slot().AutoWidth()
			[SNew(SBox).IsEnabled_Lambda([this] { return bPanesReady; })
				[Studio::Tool("Icons.Play", TEXT("沙盒"), [this] { FocusPane(EPane::Sandbox); }, TEXT("在独立世界中实战测试当前草稿"), FStyleColors::AccentBlue)]]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Plus", TEXT("模板库"), [this] { OpenTemplates(); }, TEXT("浏览模板，绑定预览资源并创建技能集"), FStyleColors::AccentBlue)]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Plus", TEXT("新建技能集"), [this] { NewSkill(false); })]
			+ SHorizontalBox::Slot().AutoWidth()
			[SNew(SBox).IsEnabled_Lambda([this] { return Document->Valid(); })
				[Studio::Tool("Icons.AddCircle", TEXT("添加技能"), [this] { NewSkill(true); }, TEXT("添加到当前技能集并配置路由与输入"))]]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.FolderOpen", TEXT("打开"), [this] { Browse(); }, TEXT("打开技能集  默认 Ctrl+O"))]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).IsEnabled_Lambda([this] { return Document->Dirty(Document->Current()); })
				[Studio::Tool("Icons.Save", TEXT("保存"), [this] { Save(); }, TEXT("保存当前源文件  默认 Ctrl+S"))]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).IsEnabled_Lambda([this] { return Document->Dirty(); })
				[Studio::Tool("Icons.SaveModified", TEXT("全部保存"), [this] { SaveAll(); }, TEXT("校验并一并保存所有改动的技能文件    默认 Ctrl+Shift+S"))]
			]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Rotate90CounterClockwise", {}, [this] { if (Document->Undo()) { Refresh(); } }, TEXT("撤销源码修改  Ctrl+Z"))]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Rotate90Clockwise", {}, [this] { if (Document->Undo(true)) { Refresh(); } }, TEXT("重做  Ctrl+Y"))]
			+ SHorizontalBox::Slot().AutoWidth().Padding(10, 0)
			[Studio::Tool("Icons.Check", TEXT("校验"), [this] { CheckSet(); }, TEXT("校验整个技能集  默认 Ctrl+Enter"), FStyleColors::AccentBlue)]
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
		const auto Mark = Studio::Glyph("DreamSkill", FStyleColors::AccentBlue, 44);
#if WITH_DEV_AUTOMATION_TESTS
		WelcomeMark = Mark;
#endif
		return SNew(SBox).VAlign(VAlign_Center).HAlign(HAlign_Center)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[Mark]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 18, 0, 6)[Studio::Label(TEXT("技能工作区"), FStyleColors::ForegroundHeader, 21, true)]
			+ SVerticalBox::Slot().AutoHeight()[Studio::Label(TEXT("选择模板或打开 .dsks，编排动作并在战斗沙盒里试用。"), FStyleColors::Foreground, 11)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 24, 0, 0)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 12, 0)[Studio::Surface(FStyleColors::Primary, Studio::Tool("Icons.Plus", TEXT("从模板创建"), [this] { OpenTemplates(); }, TEXT("选择战斗或交互模板"), FStyleColors::ForegroundHover), 4, true)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 12, 0)[Studio::Tool("Icons.Plus", TEXT("新建技能集"), [this] { NewSkill(false); })]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Surface(FStyleColors::SelectParent, Studio::Tool("Icons.FolderOpen", TEXT("打开技能集"), [this] { Browse(); }, TEXT("默认 Ctrl+O"), FStyleColors::AccentBlue), 4, true)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(12, 0, 0, 0)[Studio::Surface(FStyleColors::Header, Studio::Tool("Icons.Play", TEXT("两段连招"), [this] { OpenExample(); }), 4, true)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(12, 0, 0, 0)[Studio::Surface(FStyleColors::Header, Studio::Tool("Icons.Play", TEXT("分层打击示例"), [this] { OpenLayered(); }, TEXT("使用 Manny 模板、Niagara 和 DreamStage 轨道")), 4, true)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(12, 0, 0, 0)[Studio::Surface(FStyleColors::Header, Studio::Tool("Icons.Play", TEXT("多人对战示例"), [this] { OpenDuel(); }), 4, true)]
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 10, 0, 0)
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Play", TEXT("机关与护盾示例    ·    角色与时钟"), [this] { OpenMinimal(); },
					TEXT("查看无骨架开门和被动护盾的显式角色"), FStyleColors::AccentBlue)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(12, 0, 0, 0)[Studio::Tool("Icons.Play", TEXT("双人交互示例    ·    月影 / 追击 / 救援"),
					[this] { OpenPaired(); }, TEXT("在同一视口检查两套骨架、接触与同步"), FStyleColors::AccentBlue)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(12, 0, 0, 0)[Studio::Tool("Icons.Play", TEXT("星海终焉示例"),
					[this] { OpenStarfall(); }, TEXT("比较局部曝光、原场景、短版和关闭演出"), FStyleColors::AccentBlue)]]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 10, 0, 0)
			[Studio::Tool("Icons.Play", TEXT("摄影机轨迹示例    ·    环绕 / 推轨 / Sequencer"), [this] { OpenCameraRig(); },
				TEXT("在自由视口编辑镜头，画中画同步预览"), FStyleColors::AccentBlue)]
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
