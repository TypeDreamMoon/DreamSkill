// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskSlate.h"
#include "SDskBatch.h"
#include "SDskDiagnostics.h"
#include "SDskLiveDebugger.h"
#include "SDskVariantPanel.h"
#include "SDskContentAudit.h"
#include "SDskProfiler.h"
#include "SDskLoadoutPanel.h"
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
#include "Framework/SlateDelegates.h"
#include "Layout/WidgetPath.h"
#include "Misc/ConfigCacheIni.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SScrollBox.h"

namespace UE::DreamSkill::Editor
{
	namespace Docking
	{
		// Floating tabs live in a different SWindow and bypass the workspace's preview key handler.
		class SPaneKeys final : public SCompoundWidget
		{
		public:
			SLATE_BEGIN_ARGS(SPaneKeys) {}
				SLATE_DEFAULT_SLOT(FArguments, Content)
				SLATE_EVENT(FOnKeyDown, OnPreview)
			SLATE_END_ARGS()
			void Construct(const FArguments& Args)
			{
				Preview = Args._OnPreview;
				ChildSlot[Args._Content.Widget];
			}
			virtual FReply OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override
			{
				return Preview.IsBound() ? Preview.Execute(Geometry, Event) : FReply::Unhandled();
			}
		private:
			FOnKeyDown Preview;
		};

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
			{ "DreamSkill.RegisteredTracks", TEXT("注册轨道"), "Timeline" },
			{ "DreamSkill.Batch", TEXT("批量编辑"), "Details" },
			{ "DreamSkill.Diagnostics", TEXT("诊断中心"), "Source" },
			{ "DreamSkill.LiveDebugger", TEXT("PIE 调试"), "Replay" },
			{ "DreamSkill.Compiled", TEXT("编译结果"), "Details" },
			{ "DreamSkill.Loadouts", TEXT("角色与武器"), "Skills" },
			{ "DreamSkill.Variant", TEXT("技能变体"), "Action" },
			{ "DreamSkill.Audit", TEXT("引用与校验"), "Files" },
			{ "DreamSkill.Profiler", TEXT("技能性能"), "Timeline" }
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
			[this](TSharedRef<SDockTab>) { RememberSelection(); ClosePanes(); }));
		if (bPersistPanes)
		{
			if (const auto* Config = GConfig->FindConfigFile(GEditorPerProjectIni)) { Preferences.Load(*Config); Recent.Load(*Config); }
		}
		PaneManager->SetOnPersistLayout(FTabManager::FOnPersistLayout::CreateSPLambda(SharedThis(this),
			[this](const TSharedRef<FTabManager::FLayout>& Layout)
			{
				if (bRestoring || !bPanesReady || !Layout->GetPrimaryArea().IsValid()) { return; }
				if (bPersistPanes) { FLayoutSaveRestore::SaveToConfig(GEditorLayoutIni, Layout); }
				else { Preferences.SessionLayouts.Add(Layout->GetLayoutName(), Layout->ToString()); }
			}));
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
		Timeline->bMagnet = Preferences.bMagnet;
		Timeline->bSnap = Preferences.bSnap;
		bLoop = Preferences.bLoop;
		Speed = Preferences.Speed;
		PaneContent[int32(EPane::Effects)] = EffectsPane();
		PaneContent[int32(EPane::Registered)] = SAssignNew(Registered, SDskRegisteredTracks, SharedThis(this));
		PaneContent[int32(EPane::Batch)] = BatchPane();
		PaneContent[int32(EPane::Diagnostics)] = DiagnosticsPane();
		PaneContent[int32(EPane::LiveDebugger)] = SNew(SDskLiveDebugger).Workspace(Document);
		PaneContent[int32(EPane::Compiled)] = CompiledPane();
		PaneContent[int32(EPane::Profiler)] = SAssignNew(Profiler, SDskProfiler);
		PaneContent[int32(EPane::Audit)] = SAssignNew(AuditPanel, SDskContentAudit, SharedThis(this));
		PaneContent[int32(EPane::Variant)] = SAssignNew(Variants, SDskVariantPanel)
			.Workspace(Document).Selection_Lambda([this] { return Selected; })
			.CanCreate_Lambda([this]
			{
				return !PendingProperties() && !RigPending() && !Registered->Pending() && (!LoadoutPanel || !LoadoutPanel->Pending());
			})
			.OnCreated_Lambda([this](const FString& Path, FName State)
			{
				if (ConfirmDiscard() && Open(Path) && Document->Valid()) { Select(State, 0); FocusPane(EPane::Preview); }
			});
		PaneContent[int32(EPane::Loadouts)] = SAssignNew(LoadoutPanel, SDskLoadoutPanel)
			.Workspace(Document)
			.CanEdit_Lambda([this] { return !PendingProperties() && !RigPending() && !Registered->Pending() && !Variants->HasPending(); })
			.OnOpen_Lambda([this](const FString& Path)
			{
				if (ConfirmDiscard() && Open(Path) && Document->Valid()) { FocusPane(EPane::Preview); }
			});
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
			PaneContent[I] = SNew(Docking::SPaneKeys)
				.OnPreview(FOnKeyDown::CreateSPLambda(SharedThis(this), [this](const FGeometry&, const FKeyEvent& Event)
				{
					const auto* Path = Event.GetEventPath();
					return Path && Path->ContainsWidget(this) ? FReply::Unhandled() : StudioKey(Event);
				}))[PaneContent[I].ToSharedRef()];
			PaneManager->RegisterTabSpawner(Spec.Id, FOnSpawnTab::CreateSPLambda(SharedThis(this),
				[this, I](const FSpawnTabArgs&)
				{
					auto Tab = SNew(SDockTab).TabRole(ETabRole::PanelTab)
						.Label(FText::FromString(Docking::Panes[I].Title))
						[PaneContent[I].ToSharedRef()];
					Tab->SetOnTabActivated(SDockTab::FOnTabActivatedCallback::CreateSPLambda(SharedThis(this),
						[this, I](TSharedRef<SDockTab>, ETabActivationCause) { Activated(EPane(I)); }));
					if (EPane(I) == EPane::Profiler)
					{
						Tab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateSPLambda(Profiler.ToSharedRef(),
							[Panel = Profiler.ToWeakPtr()](TSharedRef<SDockTab>) { if (const auto Live = Panel.Pin()) { Live->Stop(); } }));
					}
					if (EPane(I) == EPane::Sandbox)
					{
						Tab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateSPLambda(Battle.ToSharedRef(),
							[Panel = Battle.ToWeakPtr()](TSharedRef<SDockTab>) { Panel.Pin()->Stop(); }));
					}
					return Tab;
				})).SetDisplayName(FText::FromString(Spec.Title)).SetIcon(Icons::Get(Spec.Icon))
				// A floating window or the current input path may still retain the retired tab until end of frame.
				.SetReuseTabMethod(FOnFindTabToReuse::CreateSPLambda(SharedThis(this),
					[this](const FTabId& Id) { return PaneManager->FindExistingLiveTab(Id); }));
		}
	}

	void SDskWorkspace::ClosePanes()
	{
		if (!bPanesReady) { return; }
		bPlaying = false;
		Battle->Stop();
		Profiler->Stop();
		if (!bRestoring) { PaneManager->SavePersistentLayout(); }
		for (const auto& Spec : Docking::Panes)
		{
			if (const auto Tab = PaneManager->FindExistingLiveTab(FTabId(Spec.Id))) { Tab->SetContent(SNullWidget::NullWidget); }
		}
		PaneManager->CloseAllAreas();
		DockHost->SetContent(SNullWidget::NullWidget);
		bPanesReady = false;
	}

	void SDskWorkspace::SwitchLayout(EStudioLayout Layout)
	{
		if (bRestoring || Preferences.Layout == Layout) { return; }
		if (bPanesReady) { PaneManager->SavePersistentLayout(); }
		Preferences.Layout = Layout;
		if (bPanesReady) { RestorePanes(false); }
		SavePreferences();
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
		const bool Script = Preferences.Layout == EStudioLayout::Script;
		const bool Presentation = Preferences.Layout == EStudioLayout::Presentation;
		// Reuse v2 for authoring, including any local floating or closed tabs.
		const FName LayoutName = Script ? TEXT("DreamSkillScript_Layout_v1") :
			Presentation ? TEXT("DreamSkillPresentation_Layout_v1") : TEXT("DreamSkillWorkspace_Layout_v2");
		const auto Area = FTabManager::NewPrimaryArea();
		const auto Default = FTabManager::NewLayout(LayoutName)->AddArea(Area);
		if (Presentation)
		{
			Area->SetOrientation(Orient_Vertical)
				->Split(FTabManager::NewSplitter()->SetOrientation(Orient_Horizontal)->SetSizeCoefficient(.64f)
					->Split(Stack(.66f, { EPane::Preview, EPane::Pair, EPane::Graph, EPane::Source, EPane::Roles }))
					->Split(Stack(.34f, { EPane::Rig, EPane::Bindings, EPane::Details, EPane::Duel, EPane::Skills, EPane::Files })))
				->Split(Stack(.36f, { EPane::Effects, EPane::Timeline, EPane::Registered, EPane::Replay, EPane::Batch, EPane::Diagnostics }));
		}
		else
		{
			Area->SetOrientation(Orient_Horizontal)
				->Split(Script ? Stack(.185f, { EPane::Files, EPane::Skills }) : Stack(.185f, { EPane::Skills, EPane::Files }))
				->Split(FTabManager::NewSplitter()->SetOrientation(Orient_Vertical)->SetSizeCoefficient(.815f)
					->Split(FTabManager::NewSplitter()->SetOrientation(Orient_Horizontal)->SetSizeCoefficient(Script ? .65f : .56f)
						->Split(Script ? Stack(.64f, { EPane::Source, EPane::Graph, EPane::Preview, EPane::Pair, EPane::Roles })
							: Stack(.60f, { EPane::Preview, EPane::Pair, EPane::Graph, EPane::Source, EPane::Roles }))
						->Split(Script ? Stack(.36f, { EPane::Replay, EPane::Details, EPane::Rig, EPane::Bindings, EPane::Duel })
							: Stack(.40f, { EPane::Details, EPane::Rig, EPane::Replay, EPane::Bindings, EPane::Duel })))
					->Split(Script ? Stack(.35f, { EPane::Diagnostics, EPane::Batch, EPane::Timeline, EPane::Effects, EPane::Registered })
						: Stack(.44f, { EPane::Timeline, EPane::Effects, EPane::Registered, EPane::Batch, EPane::Diagnostics })));
		}
		auto Layout = bPersistPanes && !Reset ? FLayoutSaveRestore::LoadFromConfig(GEditorLayoutIni, Default) : Default;
		if (!bPersistPanes && !Reset)
		{
			if (const auto* Snapshot = Preferences.SessionLayouts.Find(LayoutName))
			{
				const auto Saved = FTabManager::FLayout::NewFromString(*Snapshot);
				if (Saved && Saved->GetPrimaryArea().IsValid() && Saved->GetLayoutName() == LayoutName) { Layout = Saved.ToSharedRef(); }
			}
		}
		if (Layout != Default && !Script && !Presentation)
		{
			// Extend earlier layouts without replacing the user's dock arrangement.
			FLayoutExtender Extender;
			Extender.ExtendLayout(FTabId("DreamSkill.Timeline"), ELayoutExtensionPosition::After,
				FTabManager::FTab(FTabId("DreamSkill.Diagnostics"), ETabState::OpenedTab));
			Extender.ExtendLayout(FTabId("DreamSkill.Timeline"), ELayoutExtensionPosition::After,
				FTabManager::FTab(FTabId("DreamSkill.Batch"), ETabState::OpenedTab));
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
		FLayoutExtender DebugTabs;
		DebugTabs.ExtendLayout(FTabId("DreamSkill.Diagnostics"), ELayoutExtensionPosition::After,
			FTabManager::FTab(FTabId("DreamSkill.LiveDebugger"), ETabState::ClosedTab));
		DebugTabs.ExtendLayout(FTabId("DreamSkill.Details"), ELayoutExtensionPosition::After,
			FTabManager::FTab(FTabId("DreamSkill.Compiled"), ETabState::ClosedTab));
		for (const TCHAR* Tab : { TEXT("DreamSkill.Loadouts"), TEXT("DreamSkill.Variant") })
		{
			DebugTabs.ExtendLayout(FTabId("DreamSkill.Source"), ELayoutExtensionPosition::After,
				FTabManager::FTab(FTabId(Tab), ETabState::ClosedTab));
		}
		DebugTabs.ExtendLayout(FTabId("DreamSkill.Diagnostics"), ELayoutExtensionPosition::After,
			FTabManager::FTab(FTabId("DreamSkill.Audit"), ETabState::ClosedTab));
		DebugTabs.ExtendLayout(FTabId("DreamSkill.Timeline"), ELayoutExtensionPosition::After,
			FTabManager::FTab(FTabId("DreamSkill.Profiler"), ETabState::ClosedTab));
		Layout->ProcessExtensions(DebugTabs);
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
		case EPane::Compiled: InspectCompiledAction(); break;
		case EPane::Sandbox: bPlaying = false; break;
		case EPane::Registered: Registered->Poll(); break;
		case EPane::Batch: BatchPanel->Refresh(Document, Selected); break;
		case EPane::Diagnostics: Diagnostics->Refresh(); break;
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

	void SDskWorkspace::WindowMenu(FMenuBuilder& Menu)
	{
		Menu.AddSubMenu(INVTEXT("工作区布局"), INVTEXT("各布局单独记住停靠位置，切换时保留草稿。"),
			FNewMenuDelegate::CreateSPLambda(SharedThis(this), [this](FMenuBuilder& Submenu)
			{
				auto Add = [this, &Submenu](EStudioLayout Layout, const FText& Title, const FText& Tip)
				{
					Submenu.AddMenuEntry(Title, Tip, {}, FUIAction(
						FExecuteAction::CreateSP(SharedThis(this), &SDskWorkspace::SwitchLayout, Layout),
						FCanExecuteAction(), FIsActionChecked::CreateSPLambda(SharedThis(this),
							[this, Layout] { return Preferences.Layout == Layout; })), NAME_None, EUserInterfaceActionType::RadioButton);
				};
				Add(EStudioLayout::Authoring, INVTEXT("制作"), INVTEXT("技能、预览、属性和时间轴"));
				Add(EStudioLayout::Presentation, INVTEXT("演出"), INVTEXT("放大预览，查看镜头与演出轨道"));
				Add(EStudioLayout::Script, INVTEXT("脚本调试"), INVTEXT("文件、源码、回放和诊断中心"));
			}));
		Menu.AddMenuEntry(INVTEXT("恢复默认布局"), INVTEXT("只重置当前布局的停靠位置，保留当前草稿和其他布局。"), {},
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { RestorePanes(true); }),
				FCanExecuteAction::CreateSPLambda(SharedThis(this), [this] { return bPanesReady; })));
		Menu.AddMenuSeparator();
		for (int32 I = 0; I < PaneContent.Num(); ++I)
		{
			const auto& Spec = Docking::Panes[I];
			Menu.AddMenuEntry(FText::FromString(Spec.Title), {}, Icons::Get(Spec.Icon),
				PaneAction(EPane(I)));
		}
	}

	void SDskWorkspace::ExamplesMenu(FMenuBuilder& Menu)
	{
		Menu.AddMenuEntry(INVTEXT("角色与武器套装示例"), INVTEXT("对比共用角色、武器槽位与不同攻击版本。"), Icons::Get("Skills"),
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { OpenProductionExample(); })));
		Menu.BeginSection("Court", INVTEXT("Glass Court  ·  大招与处决"));
		Menu.AddMenuEntry(INVTEXT("剑士 Lyra"), INVTEXT("打开 CourtBlade，定位 Zenith 蓄力镜头"), Icons::Get("Skills"),
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { OpenCourt(false); })));
		Menu.AddMenuEntry(INVTEXT("长枪 Sol"), INVTEXT("打开 CourtLance，定位 Zenith 蓄力镜头"), Icons::Get("Skills"),
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { OpenCourt(true); })));
		Menu.EndSection();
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
	}
}
