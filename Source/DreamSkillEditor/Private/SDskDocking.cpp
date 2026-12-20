// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskSlate.h"
#include "SDskPreview.h"
#include "SDskReplay.h"
#include "SDskRoles.h"
#include "SDskPair.h"
#include "SDskSandbox.h"
#include "SDskTimeline.h"
#include "SDskRegisteredTracks.h"
#include "Framework/Docking/LayoutService.h"
#include "Framework/Docking/LayoutExtender.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SScrollBox.h"

namespace UE::DreamSkill::Editor
{
	namespace Docking
	{
		struct FPanel
		{
			FName Id;
			const TCHAR* Title;
			FName Icon;
		};
		const FPanel Panes[] = {
			{ "DreamSkill.Skills", TEXT("技能"), "Skills" },
			{ "DreamSkill.Files", TEXT("文件"), "Files" },
			{ "DreamSkill.Preview", TEXT("角色预览"), "Preview" },
			{ "DreamSkill.Graph", TEXT("状态图"), "Graph" },
			{ "DreamSkill.Source", TEXT("源码"), "Source" },
			{ "DreamSkill.Details", TEXT("属性"), "Details" },
			{ "DreamSkill.Replay", TEXT("回放"), "Replay" },
			{ "DreamSkill.Bindings", TEXT("资源"), "Bindings" },
			{ "DreamSkill.Duel", TEXT("对战"), "Duel" },
			{ "DreamSkill.Timeline", TEXT("时间轴"), "Timeline" },
			{ "DreamSkill.Roles", TEXT("角色与时钟"), "Action" },
			{ "DreamSkill.Pair", TEXT("双人交互"), "Duel" },
			{ "DreamSkill.Rig", TEXT("镜头"), "Preview" },
			{ "DreamSkill.Effects", TEXT("演出轨道"), "Timeline" },
			{ "DreamSkill.Sandbox", TEXT("战斗沙盒"), "Duel" },
			{ "DreamSkill.RegisteredTracks", TEXT("注册轨道"), "Timeline" }
		};
	}

	void SDskWorkspace::InitPanes(TSharedPtr<SDockTab> Owner)
	{
		static_assert(UE_ARRAY_COUNT(Docking::Panes) == int32(EPane::Count));
		// Tests and offscreen captures use their own owner and never read or save a user's layout.
		bPersistPanes = Owner.IsValid() && !FApp::IsUnattended() && !GIsAutomationTesting;
		if (!Owner) { Owner = TestOwner = SNew(SDockTab).TabRole(ETabRole::NomadTab); }
		PaneManager = FGlobalTabmanager::Get()->NewTabManager(Owner.ToSharedRef());
		Owner->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateSPLambda(SharedThis(this),
			[this](TSharedRef<SDockTab>) { ClosePanes(); }));
		if (bPersistPanes)
		{
			PaneManager->SetOnPersistLayout(FTabManager::FOnPersistLayout::CreateSPLambda(SharedThis(this),
				[this](const TSharedRef<FTabManager::FLayout>& Layout)
				{
					if (!bRestoring && Layout->GetPrimaryArea().IsValid()) { FLayoutSaveRestore::SaveToConfig(GEditorLayoutIni, Layout); }
				}));
		}
		PaneContent.SetNum(int32(EPane::Count));
		PaneContent[int32(EPane::Skills)] = Browser(false);
		PaneContent[int32(EPane::Files)] = Browser(true);
		PaneContent[int32(EPane::Preview)] = SAssignNew(Preview, SDskPreview);
		PaneContent[int32(EPane::Graph)] = GraphPane();
		PaneContent[int32(EPane::Source)] = SourcePane();
		PaneContent[int32(EPane::Details)] = InspectorPane();
		PaneContent[int32(EPane::Replay)] = Studio::Surface(FStyleColors::Panel, SAssignNew(Replay, SDskReplay, Document), FMargin(9, 5));
		PaneContent[int32(EPane::Bindings)] = Preview->BindingPanel();
		PaneContent[int32(EPane::Duel)] = Preview->SparringPanel();
		Preview->ShowPartners = [this]
		{
			FocusPane(EPane::Preview);
			FocusPane(EPane::Duel);
			if (!Preview->Arena->bEnabled) { Preview->UpdatePartners(1, true); }
		};
		PaneContent[int32(EPane::Timeline)] = TimelinePane();
		PaneContent[int32(EPane::Effects)] = EffectsPane();
		PaneContent[int32(EPane::Registered)] = SAssignNew(Registered, SDskRegisteredTracks, SharedThis(this));
		PaneContent[int32(EPane::Rig)] = RigPane();
		PaneContent[int32(EPane::Sandbox)] = SAssignNew(Battle, SDskSandbox, Document);
		PaneContent[int32(EPane::Pair)] = SAssignNew(Paired, SDskPair);
		Paired->OnJump = [this](int32 Time) { bPlaying = false; Seek(Time); };
		Paired->OnMessage = [this](FString Text) { Status = MoveTemp(Text); };
		Paired->OnHold = [this](int32 A, int32 B) { Timeline->PairHolds(A, B); };
		Paired->OnExample = [this] { OpenPaired(); };
		Timeline->OnPairHold = [this](int32 Index) { Paired->ToggleHold(Index); };
		PaneContent[int32(EPane::Roles)] = SAssignNew(Roles, SDskRoles);
		Roles->OnReveal = [this](const FDreamSkillRoleDeclaration& Role)
		{
			Reveal(Role.SourceFile, Role.SourceLine, Role.SourceColumn);
		};
		for (int32 I = 0; I < PaneContent.Num(); ++I)
		{
			const auto& Spec = Docking::Panes[I];
			PaneManager->RegisterTabSpawner(Spec.Id, FOnSpawnTab::CreateSPLambda(SharedThis(this),
				[this, I](const FSpawnTabArgs&)
				{
					auto Tab = SNew(SDockTab).TabRole(ETabRole::PanelTab)
						.Label(FText::FromString(Docking::Panes[I].Title))
						[PaneContent[I].ToSharedRef()];
					Tab->SetOnTabActivated(SDockTab::FOnTabActivatedCallback::CreateSPLambda(SharedThis(this),
						[this, I](TSharedRef<SDockTab>, ETabActivationCause) { Activated(EPane(I)); }));
					if (EPane(I) == EPane::Sandbox)
					{
						Tab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateSPLambda(Battle.ToSharedRef(),
							[Panel = Battle.ToWeakPtr()](TSharedRef<SDockTab>) { Panel.Pin()->Stop(); }));
					}
					return Tab;
				})).SetDisplayName(FText::FromString(Spec.Title)).SetIcon(Icons::Get(Spec.Icon));
		}
	}

	void SDskWorkspace::ClosePanes()
	{
		if (!bPanesReady) { return; }
		bPlaying = false;
		Battle->Stop();
		if (bPersistPanes && !bRestoring) { PaneManager->SavePersistentLayout(); }
		for (const auto& Spec : Docking::Panes)
		{
			if (const auto Tab = PaneManager->FindExistingLiveTab(FTabId(Spec.Id))) { Tab->SetContent(SNullWidget::NullWidget); }
		}
		PaneManager->CloseAllAreas();
		DockHost->SetContent(SNullWidget::NullWidget);
		bPanesReady = false;
	}

	void SDskWorkspace::RestorePanes(bool Reset)
	{
		TGuardValue<bool> Lock(bRestoring, true);
		ClosePanes();
		auto Stack = [](float Size, std::initializer_list<EPane> Members)
		{
			auto Group = FTabManager::NewStack()->SetSizeCoefficient(Size);
			for (auto Id : Members) { Group->AddTab(Docking::Panes[int32(Id)].Id, ETabState::OpenedTab); }
			return Group->SetForegroundTab(Docking::Panes[int32(*Members.begin())].Id);
		};
		const auto Default = FTabManager::NewLayout("DreamSkillWorkspace_Layout_v2")->AddArea(
			FTabManager::NewPrimaryArea()->SetOrientation(Orient_Horizontal)
				->Split(Stack(0.185f, { EPane::Skills, EPane::Files }))
				->Split(FTabManager::NewSplitter()->SetOrientation(Orient_Vertical)->SetSizeCoefficient(0.815f)
					->Split(FTabManager::NewSplitter()->SetOrientation(Orient_Horizontal)->SetSizeCoefficient(0.56f)
						->Split(Stack(0.60f, { EPane::Preview, EPane::Pair, EPane::Graph, EPane::Source, EPane::Roles }))
						->Split(Stack(0.40f, { EPane::Details, EPane::Rig, EPane::Replay, EPane::Bindings, EPane::Duel })))
					->Split(Stack(0.44f, { EPane::Timeline, EPane::Effects, EPane::Registered }))));
		auto Layout = bPersistPanes && !Reset ? FLayoutSaveRestore::LoadFromConfig(GEditorLayoutIni, Default) : Default;
		if (Layout != Default)
		{
			// Extend earlier layouts without replacing the user's dock arrangement.
			FLayoutExtender Extender;
			Extender.ExtendLayout(FTabId("DreamSkill.Timeline"), ELayoutExtensionPosition::After,
				FTabManager::FTab(FTabId("DreamSkill.RegisteredTracks"), ETabState::OpenedTab));
			Extender.ExtendLayout(FTabId("DreamSkill.Timeline"), ELayoutExtensionPosition::After,
				FTabManager::FTab(FTabId("DreamSkill.Effects"), ETabState::OpenedTab));
			Extender.ExtendLayout(FTabId("DreamSkill.Preview"), ELayoutExtensionPosition::After,
				FTabManager::FTab(FTabId("DreamSkill.Pair"), ETabState::OpenedTab));
			Extender.ExtendLayout(FTabId("DreamSkill.Bindings"), ELayoutExtensionPosition::After,
				FTabManager::FTab(FTabId("DreamSkill.Duel"), ETabState::OpenedTab));
			Extender.ExtendLayout(FTabId("DreamSkill.Source"), ELayoutExtensionPosition::After,
				FTabManager::FTab(FTabId("DreamSkill.Roles"), ETabState::OpenedTab));
			Extender.ExtendLayout(FTabId("DreamSkill.Details"), ELayoutExtensionPosition::After,
				FTabManager::FTab(FTabId("DreamSkill.Rig"), ETabState::OpenedTab));
			Layout->ProcessExtensions(Extender);
		}
		auto Content = PaneManager->RestoreFrom(Layout, nullptr);
		if (!Content && Layout != Default) { Content = PaneManager->RestoreFrom(Default, nullptr); }
		if (Content)
		{
			DockHost->SetContent(Content.ToSharedRef());
			bPanesReady = true;
		}
	}

	void SDskWorkspace::Activated(EPane Pane)
	{
		switch (Pane)
		{
		case EPane::Sandbox: bPlaying = false; break;
		case EPane::Registered: Registered->Poll(); break;
		case EPane::Graph: ViewMode = EView::Graph; break;
		case EPane::Source: ViewMode = EView::Source; break;
		case EPane::Preview: ViewMode = EView::Preview; break;
		case EPane::Roles: ViewMode = EView::Roles; Roles->Poll(); break;
		case EPane::Pair: ViewMode = EView::Pair; break;
		case EPane::Details: Side = ESide::Details; break;
		case EPane::Replay: Side = ESide::Replay; break;
		default: break;
		}
	}

	void SDskWorkspace::FocusPane(EPane Pane)
	{
		if (!bPanesReady || bRestoring) { return; }
		const FTabId Id(Docking::Panes[int32(Pane)].Id);
		if (const auto Existing = PaneManager->FindExistingLiveTab(Id)) { Existing->ActivateInParent(ETabActivationCause::SetDirectly); }
		else { PaneManager->TryInvokeTab(Id); }
		Activated(Pane);
	}

	TSharedRef<SWidget> SDskWorkspace::WindowMenu()
	{
		FMenuBuilder Menu(true, nullptr);
		for (int32 I = 0; I < PaneContent.Num(); ++I)
		{
			const auto& Spec = Docking::Panes[I];
			Menu.AddMenuEntry(FText::FromString(Spec.Title), {}, Icons::Get(Spec.Icon),
				FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this, I] { FocusPane(EPane(I)); })));
		}
		Menu.AddMenuSeparator();
		Menu.AddMenuEntry(INVTEXT("摄影机轨迹示例"), INVTEXT("编辑环绕与推轨镜头，在画中画查看最终机位"), Icons::Get("Preview"),
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { OpenCameraRig(); })));
		Menu.AddMenuEntry(INVTEXT("星海终焉示例"), INVTEXT("对照观看者策略与本地镜头回场"), Icons::Get("Preview"),
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { OpenStarfall(); })));
		Menu.AddMenuEntry(INVTEXT("双人交互示例"), INVTEXT("检查月影、追击与救援的接触姿态和同步标记"), Icons::Get("Duel"),
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { OpenPaired(); })));
		Menu.AddMenuEntry(INVTEXT("机关与护盾示例"), INVTEXT("查看双开关、门轴与被动护盾的角色声明和运行时钟"), Icons::Get("Action"),
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { OpenMinimal(); })));
		Menu.AddMenuEntry(INVTEXT("多人对战示例"), INVTEXT("查看多个对手的接触和反应"), Icons::Get("Duel"),
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { OpenDuel(); })));
		Menu.AddMenuEntry(INVTEXT("分层打击示例"), INVTEXT("查看两臂动画、粒子和手部判定"), {},
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { OpenLayered(); })));
		Menu.AddMenuEntry(INVTEXT("两段连招示例"), INVTEXT("查看输入缓冲和连招窗口"), {},
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { OpenExample(); })));
		Menu.AddMenuSeparator();
		Menu.AddMenuEntry(INVTEXT("恢复默认布局"), INVTEXT("保留当前草稿和回放，重新停靠所有工作区面板。"), {},
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { RestorePanes(true); })));
		return Menu.MakeWidget();
	}
}
