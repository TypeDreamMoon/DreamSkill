// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskSlate.h"
#include "DskSkillWizard.h"
#include "SDskDiagnostics.h"
#include "SDskLoadoutPanel.h"
#include "NiagaraSystem.h"
#include "Misc/PackageName.h"
#include "DskSourceText.h"
#include "SDskPreview.h"
#include "SDskPair.h"
#include "SDskTimeline.h"
#include "SDskRegisteredTracks.h"
#include "SDskReplay.h"
#include "Interfaces/IPluginManager.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"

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
		if (ProductionPending()) { Status = TEXT("请先完成或还原套装清单和变体草稿。"); return; }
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

	bool SDskWorkspace::OpenProductionExample()
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (!Plugin || !ConfirmDiscard()) { return false; }
		const FString Folder = Plugin->GetBaseDir() / TEXT("Examples/Production");
		if (!Open(Folder / TEXT("ScoutQuick.dsks")) || !Document->Valid()) { return false; }
		Select(TEXT("Primary.Jab"), 120);
		FocusPane(EPane::Skills);
		FocusPane(EPane::Timeline);
		FocusPane(EPane::Loadouts);
		if (!LoadoutPanel->OpenManifest(FPaths::ConvertRelativePathToFull(Folder / TEXT("Scout.loadouts.json")))
			|| !LoadoutPanel->Review())
		{
			Status = TEXT("套装预检有问题，参见角色与武器。");
			return false;
		}
		Status = TEXT("两套武器共用角色与路由。制作菜单可派生技能或批量校验。");
		return true;
	}

	bool SDskWorkspace::OpenCourt(bool bLance)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (!Plugin || !ConfirmDiscard()) { return false; }
		const FString Base = Plugin->GetBaseDir() / TEXT("Examples/Playground");
		if (!Open(Base / (bLance ? TEXT("CourtLance.dsks") : TEXT("CourtBlade.dsks")))) { return false; }
		const FName Cast(TEXT("Ultimate.Cast"));
		const auto* Action = Document->FindAction(Cast);
		if (!Action) { return false; }
		Select(Cast, Action->Markers.FindRef(TEXT("Charge")));
		FocusPane(EPane::Skills);
		FocusPane(EPane::Details);
		FocusPane(EPane::Timeline);
		FocusPane(EPane::Preview);
		Preview->SetViewPolicy(EDreamSkillViewPolicy::Authored);
		return true;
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
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Surface(FStyleColors::SelectParent, Studio::Tool("Icons.FolderOpen", TEXT("打开技能集"), [this] { Browse(); }, TEXT("打开 .dsks 文件"), FStyleColors::AccentBlue), 4, true)]
			]
			+ SVerticalBox::Slot().AutoHeight()[RecentList()]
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
