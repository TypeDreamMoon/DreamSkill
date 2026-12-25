// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskLivePreview.h"
#include "DreamSkillScenePreview.h"
#include "SDskRegisteredTracks.h"
#include "SDskContentAudit.h"
#include "Editor.h"
#include "DskSlate.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/AppStyle.h"
#include "Widgets/Docking/SDockTab.h"

namespace UE::DreamSkill::Editor
{
	FUIAction SDskWorkspace::StudioAction(EStudioCommand Command)
	{
		return FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this, Command]
		{
			switch (Command)
			{
			case EStudioCommand::Open: Browse(); break;
			case EStudioCommand::Save: Save(); break;
			case EStudioCommand::SaveAll: SaveAll(); break;
			case EStudioCommand::Validate: CheckSet(); break;
			case EStudioCommand::Play: TogglePlay(); break;
			case EStudioCommand::Back: StepFrame(-1); break;
			case EStudioCommand::Forward: StepFrame(1); break;
			default: break;
			}
		}), FCanExecuteAction::CreateSPLambda(SharedThis(this), [this, Command]
		{
			switch (Command)
			{
			case EStudioCommand::Open: return true;
			case EStudioCommand::Save: return Document->Dirty(Document->Current());
			case EStudioCommand::SaveAll: return Document->Dirty();
			case EStudioCommand::Validate: return !Document->Root().IsEmpty();
			default: return Document->Valid();
			}
		}));
	}

	FUIAction SDskWorkspace::HistoryAction(bool Redo)
	{
		return FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this, Redo]
		{
			if (Document->Undo(Redo)) { Refresh(); }
		}), FCanExecuteAction::CreateSPLambda(SharedThis(this), [this, Redo] { return Document->CanUndo(Redo) && !PendingProperties() && !RigPending() && !Registered->Pending(); }));
	}

	FUIAction SDskWorkspace::PaneAction(EPane Pane)
	{
		return FUIAction(FExecuteAction::CreateSP(SharedThis(this), &SDskWorkspace::FocusPane, Pane),
			FCanExecuteAction::CreateSPLambda(SharedThis(this), [this] { return bPanesReady && !bRestoring; }));
	}

	FUIAction SDskWorkspace::SceneAction()
	{
		return FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this]
		{
			if (RigPending() || PendingProperties() || Registered->Pending())
			{
				Status = TEXT("请先应用或还原未提交的属性、镜头或轨道修改。");
				return;
			}
			bPlaying = false;
			CheckSet();
			if (Document->Valid()) { LaunchScenePreview(Document->Set(), Selected, Status); }
		}), FCanExecuteAction::CreateSPLambda(SharedThis(this), [this]
		{
			return Document->Valid() && GEditor && !GEditor->PlayWorld && !GEditor->IsPlaySessionInProgress()
				&& SupportsScenePreview(Document->Set().SetId, Selected);
		}));
	}

	FUIAction SDskWorkspace::PreviewAction()
	{
		return FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { ApplyToPIE(Document->Set(), Status); }),
			FCanExecuteAction::CreateSPLambda(SharedThis(this), [this] { return Document->Valid(); }));
	}

	void SDskWorkspace::InitCommands()
	{
		Commands = MakeShared<FUICommandList>();
		Commands->MapAction(FGenericCommands::Get().Undo, HistoryAction(false));
		Commands->MapAction(FGenericCommands::Get().Redo, HistoryAction(true));
	}

	TSharedRef<SWidget> SDskWorkspace::MenuBar()
	{
		FMenuBarBuilder Bar(Commands, nullptr, &FAppStyle::Get());
		auto Group = [this, &Bar](const FText& Name, void (SDskWorkspace::*Fill)(FMenuBuilder&))
		{
			Bar.AddPullDownMenu(Name, {}, FNewMenuDelegate::CreateSP(SharedThis(this), Fill));
		};
		Group(INVTEXT("文件"), &SDskWorkspace::FileMenu);
		Group(INVTEXT("编辑"), &SDskWorkspace::EditMenu);
		Group(INVTEXT("制作"), &SDskWorkspace::ProductionMenu);
		Group(INVTEXT("调试"), &SDskWorkspace::DebugMenu);
		Group(INVTEXT("窗口"), &SDskWorkspace::WindowMenu);
		Group(INVTEXT("工具"), &SDskWorkspace::ToolsMenu);
		Group(INVTEXT("示例"), &SDskWorkspace::ExamplesMenu);
		const auto Widget = Bar.MakeWidget();
		// Detached test harnesses have no window chrome. A real editor tab owns its
		// menu through its local manager, so switching tabs restores the host menu.
		if (TestOwner) { return Widget; }
		PaneManager->SetAllowWindowMenuBar(true);
		PaneManager->SetMenuMultiBox(Bar.GetMultiBox(), Widget);
		return SNullWidget::NullWidget;
	}

	void SDskWorkspace::AddStudioEntry(FMenuBuilder& Menu, EStudioCommand Command, FName Icon, const FText& Tip)
	{
		Menu.AddMenuEntry(FText::FromString(FStudioPreferences::Title(Command)), Tip,
			FSlateIcon(FAppStyle::GetAppStyleSetName(), Icon), StudioAction(Command), NAME_None,
			EUserInterfaceActionType::Button, NAME_None, Preferences.Chord(Command).GetInputText());
	}

	void SDskWorkspace::FileMenu(FMenuBuilder& Menu)
	{
		Menu.BeginSection("Create", INVTEXT("技能集"));
		Menu.AddMenuEntry(INVTEXT("从模板创建…"), INVTEXT("浏览模板库并检查所需资源"), Icons::Get("Skills"),
			FUIAction(FExecuteAction::CreateSP(SharedThis(this), &SDskWorkspace::OpenTemplates)));
		Menu.AddMenuEntry(INVTEXT("新建技能集…"), INVTEXT("新建技能集与首个技能"), FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Plus"),
			FUIAction(FExecuteAction::CreateSP(SharedThis(this), &SDskWorkspace::NewSkill, false)));
		Menu.AddMenuEntry(INVTEXT("添加技能…"), INVTEXT("向当前技能集添加技能与输入路由"), FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.AddCircle"),
			FUIAction(FExecuteAction::CreateSP(SharedThis(this), &SDskWorkspace::NewSkill, true),
				FCanExecuteAction::CreateSPLambda(SharedThis(this), [this] { return Document->Valid(); })));
		AddStudioEntry(Menu, EStudioCommand::Open, "Icons.FolderOpen", INVTEXT("打开 .dsks 文件"));
		Menu.EndSection();
		Menu.AddSubMenu(INVTEXT("最近打开的技能集"), INVTEXT("恢复上次选择的动作与时间"),
			FNewMenuDelegate::CreateSP(SharedThis(this), &SDskWorkspace::RecentMenu));
		Menu.BeginSection("Files", INVTEXT("源码"));
		AddStudioEntry(Menu, EStudioCommand::Save, "Icons.Save", INVTEXT("仅保存当前源文件"));
		AddStudioEntry(Menu, EStudioCommand::SaveAll, "Icons.SaveModified", INVTEXT("校验并保存所有改动的技能文件"));
		Menu.AddMenuEntry(INVTEXT("迁移副本…"), INVTEXT("将完整草稿及模板预览清单导出到新目录"), Icons::Get("Files"),
			FUIAction(FExecuteAction::CreateSP(SharedThis(this), &SDskWorkspace::ExportBundle),
				FCanExecuteAction::CreateSPLambda(SharedThis(this), [this] { return Document->Valid(); })));
		Menu.EndSection();
	}

	void SDskWorkspace::EditMenu(FMenuBuilder& Menu)
	{
		Menu.AddMenuEntry(INVTEXT("撤销源码修改"), {}, FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Rotate90CounterClockwise"),
			HistoryAction(false), NAME_None, EUserInterfaceActionType::Button, NAME_None, FInputChord(EModifierKey::Control, EKeys::Z).GetInputText());
		Menu.AddMenuEntry(INVTEXT("重做源码修改"), {}, FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Rotate90Clockwise"),
			HistoryAction(true), NAME_None, EUserInterfaceActionType::Button, NAME_None, FInputChord(EModifierKey::Control, EKeys::Y).GetInputText());
		Menu.AddMenuSeparator();
		Menu.AddMenuEntry(INVTEXT("批量编辑"), INVTEXT("跨动作复制、平移片段或重命名动作"), Icons::Get("Details"), PaneAction(EPane::Batch));
		Menu.AddSubMenu(INVTEXT("快捷键与偏好"), INVTEXT("修改当前项目的工作区快捷键"),
			FNewMenuDelegate::CreateSPLambda(SharedThis(this), [this](FMenuBuilder& Submenu)
			{
				Submenu.AddWidget(PreferencesPane(), FText::GetEmpty(), true, false);
			}), true, {}, false);
	}

	void SDskWorkspace::DebugMenu(FMenuBuilder& Menu)
	{
		Menu.BeginSection("Timeline", INVTEXT("时间轴"));
		AddStudioEntry(Menu, EStudioCommand::Play, "Icons.Play", INVTEXT("播放或暂停当前动作"));
		AddStudioEntry(Menu, EStudioCommand::Back, "Icons.ArrowLeft", INVTEXT("向前逐帧查看"));
		AddStudioEntry(Menu, EStudioCommand::Forward, "Icons.ArrowRight", INVTEXT("向后逐帧查看"));
		Menu.EndSection();
		Menu.BeginSection("Run", INVTEXT("运行"));
		Menu.AddMenuEntry(INVTEXT("技能性能"), INVTEXT("观察游戏线程的阶段耗时、执行热点和资源用量。"), Icons::Get("Timeline"), PaneAction(EPane::Profiler));
		Menu.AddMenuEntry(INVTEXT("PIE 调试"), INVTEXT("选择运行中的角色，冻结、导出或模拟捕获的输入。"), Icons::Get("Replay"), PaneAction(EPane::LiveDebugger));
		Menu.AddMenuEntry(INVTEXT("输入回放"), {}, Icons::Get("Replay"), PaneAction(EPane::Replay));
		Menu.AddMenuEntry(INVTEXT("战斗沙盒"), INVTEXT("在独立世界中测试当前草稿"), Icons::Get("Duel"), PaneAction(EPane::Sandbox));
		Menu.AddMenuEntry(INVTEXT("独立演出 PIE"), INVTEXT("在新 PIE 窗口预览当前草稿。需要项目演出提供者，如 Glass Court 的 Zenith。"),
			Icons::Get("Preview"), SceneAction());
		Menu.AddMenuEntry(INVTEXT("应用到 PIE"), INVTEXT("将草稿应用到独立 PIE 的选定角色，不保存文件。"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Play"), PreviewAction());
		Menu.EndSection();
	}

	void SDskWorkspace::ReviewSources(bool bAtCaret)
	{
		if (!bPanesReady || bRestoring) { return; }
		FocusPane(EPane::Audit);
		AuditPanel->InspectCurrent(bAtCaret);
	}

	void SDskWorkspace::ProductionMenu(FMenuBuilder& Menu)
	{
		Menu.BeginSection("Authoring", INVTEXT("装配"));
		Menu.AddMenuEntry(INVTEXT("角色与武器套装"), INVTEXT("复用角色和武器槽位，检查差异后生成技能集。"), Icons::Get("Skills"), PaneAction(EPane::Loadouts));
		Menu.AddMenuEntry(INVTEXT("派生技能变体"), INVTEXT("选择继承成员，预览覆盖差异，再创建新的技能和套装。"), Icons::Get("Action"), PaneAction(EPane::Variant));
		Menu.AddMenuEntry(INVTEXT("预览资源与公共配置"), INVTEXT("载入、保存或继承角色预览配置。"), Icons::Get("Bindings"), PaneAction(EPane::Bindings));
		Menu.EndSection();
		Menu.BeginSection("Review", INVTEXT("跨文件"));
		const auto Action = [this](bool bAtCaret)
		{
			return FUIAction(FExecuteAction::CreateSP(SharedThis(this), &SDskWorkspace::ReviewSources, bAtCaret),
				FCanExecuteAction::CreateSPLambda(SharedThis(this), [this] { return bPanesReady && !bRestoring; }));
		};
		Menu.AddMenuEntry(INVTEXT("查找光标处引用"), INVTEXT("从源码定位定义、使用位置与受影响的套装。"), Icons::Get("Files"),
			Action(true), NAME_None, EUserInterfaceActionType::Button, NAME_None, FInputChord(EKeys::F, true, true, false, false).GetInputText());
		Menu.AddMenuEntry(INVTEXT("批量校验当前目录"), INVTEXT("检查保存的内容和当前源码草稿，导出团队审阅报告。"), Icons::Get("Source"), Action(false));
		Menu.EndSection();
	}

	void SDskWorkspace::ToolsMenu(FMenuBuilder& Menu)
	{
		AddStudioEntry(Menu, EStudioCommand::Validate, "Icons.Check", INVTEXT("校验整个技能集并定位问题"));
		Menu.AddMenuEntry(INVTEXT("诊断中心"), INVTEXT("检查资源、源码与执行后端"), Icons::Get("Source"), PaneAction(EPane::Diagnostics));
		Menu.AddMenuEntry(INVTEXT("资源绑定"), INVTEXT("查看预览资源"), Icons::Get("Bindings"), PaneAction(EPane::Bindings));
		Menu.AddMenuEntry(INVTEXT("编译结果"), INVTEXT("使用 UE 细节面板检查当前动作的编译值，包括引用和展开后的片段。"), Icons::Get("Details"), PaneAction(EPane::Compiled));
		Menu.AddMenuEntry(INVTEXT("注册轨道"), {}, Icons::Get("Timeline"), PaneAction(EPane::Registered));
	}

	// Keep frequent actions in a native overflow toolbar. File and edit operations
	// share the command gates and shortcuts used by the pull-down menus.
	TSharedRef<SWidget> SDskWorkspace::HeaderBar()
	{
		FSlimHorizontalToolBarBuilder Tools(Commands, FMultiBoxCustomization::None);
		Tools.SetStyle(&FAppStyle::Get(), "AssetEditorToolbar");
		const auto Add = [this, &Tools](EStudioCommand Command, FName Icon, const FText& Title)
		{
			Tools.AddToolBarButton(StudioAction(Command), NAME_None, Title,
				TAttribute<FText>::CreateSPLambda(SharedThis(this), [this, Command]
				{
					return FText::Format(INVTEXT("{0} ({1})"), FText::FromString(FStudioPreferences::Title(Command)),
						Preferences.Chord(Command).GetInputText());
				}), FSlateIcon(FAppStyle::GetAppStyleSetName(), Icon));
		};
		Add(EStudioCommand::Save, "Icons.Save", INVTEXT("保存"));
		Add(EStudioCommand::SaveAll, "Icons.SaveModified", INVTEXT("全部保存"));
		Tools.AddToolBarButton(FGenericCommands::Get().Undo);
		Tools.AddToolBarButton(FGenericCommands::Get().Redo);
		Tools.SetLabelVisibility(EVisibility::Visible);
		Tools.AddSeparator();
		Tools.AddToolBarButton(FUIAction(FExecuteAction::CreateSP(SharedThis(this), &SDskWorkspace::OpenTemplates)),
			NAME_None, INVTEXT("模板库"), INVTEXT("从模板创建新的技能集"), Icons::Get("Skills"));
		Tools.AddToolBarButton(FUIAction(FExecuteAction::CreateSP(SharedThis(this), &SDskWorkspace::NewSkill, true),
			FCanExecuteAction::CreateSPLambda(SharedThis(this), [this] { return Document->Valid(); })),
			NAME_None, INVTEXT("添加技能"), INVTEXT("向当前技能集添加技能与输入路由"), FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.AddCircle"));
		Tools.AddSeparator();
		Add(EStudioCommand::Validate, "Icons.Check", INVTEXT("校验"));
		Tools.AddToolBarButton(PaneAction(EPane::Diagnostics), NAME_None, INVTEXT("诊断"), INVTEXT("定位并检查问题"), Icons::Get("Source"));
		Tools.AddToolBarButton(PaneAction(EPane::Sandbox), NAME_None, INVTEXT("沙盒"), INVTEXT("在独立世界中实战测试当前草稿"), Icons::Get("Duel"));
		Tools.AddToolBarButton(SceneAction(), NAME_None, INVTEXT("独立演出 PIE"),
			INVTEXT("打开 Glass Court 的 Zenith 或项目支持的动作，在新 PIE 窗口演出当前草稿。"), Icons::Get("Preview"));
		Tools.AddToolBarButton(PreviewAction(), NAME_None, INVTEXT("应用到 PIE"), INVTEXT("将草稿应用到独立 PIE 的选定角色，不保存文件。"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Play"));
		return SNew(SHorizontalBox)
			.Visibility_Lambda([this] { return Document->Root().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
			+ SHorizontalBox::Slot().FillWidth(1)[Tools.MakeWidget()]
			+ SHorizontalBox::Slot().AutoWidth().MaxWidth(245).VAlign(VAlign_Center).Padding(8, 0, 14, 0)
			[
				SNew(STextBlock).Font(Studio::Font(10, true)).ColorAndOpacity(FStyleColors::Foreground)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text_Lambda([this] { return Document->Valid() ? FText::FromString(Document->Set().SetId.ToString() + TEXT("   /   ") + Selected.ToString()) : FText::GetEmpty(); })
			];
	}
}
