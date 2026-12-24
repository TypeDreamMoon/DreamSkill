// Copyright DreamMoon. All Rights Reserved.

#include "SDskLoadoutPanel.h"
#include "DskSlate.h"
#include "DskWorkspace.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/FileManager.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"

namespace UE::DreamSkill::Editor
{
	using namespace Armory;

	static FString GroupTitle(EGroup Group)
	{
		if (Group == EGroup::Character) { return TEXT("角色"); }
		return Group == EGroup::Weapon ? TEXT("武器") : TEXT("套装");
	}

	void SDskLoadoutPanel::Construct(const FArguments& Args)
	{
		Document = Args._Workspace;
		Editable = Args._CanEdit;
		OnOpen = Args._OnOpen;

		auto Tools = SNew(SWrapBox).UseAllottedSize(true);
		Tools->AddSlot()[Studio::Tool("Icons.Plus", TEXT("从当前集新建"), [this] { Start(); }, TEXT("基底目录中新建同名清单草稿"))];
		Tools->AddSlot()[SNew(SComboButton).OnGetMenuContent(this, &SDskLoadoutPanel::Manifests)
			.ButtonContent()[Studio::Label(TEXT("打开清单"))]];
		Tools->AddSlot()[Studio::Tool("Icons.Refresh", TEXT("还原"), [this]
		{
			if (Draft.File.IsEmpty() || !CanDiscard()) { return; }
			const FString Target = Draft.File;
			FDraft Loaded;
			if (FPaths::FileExists(Target) && !Loaded.Load(*Document, Target, Notice)) { bError = true; return; }
			Draft = MoveTemp(Loaded);
			Choice.Reset();
			bError = false;
			Notice = Draft.File.IsEmpty() ? TEXT("已放弃清单草稿。") : TEXT("已从磁盘还原清单。");
			Rebuild();
		}, TEXT("放弃表单更改并重新读取清单，保留已生成的文件"))];
		Tools->AddSlot()[Studio::Tool("Icons.Check", TEXT("预检"), [this] { Review(); }, TEXT("编译全部输出并检查当前磁盘版本"))];
		Tools->AddSlot()[SNew(SButton).Tag(TEXT("Loadouts.Generate"))
			.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("PrimaryButton"))
			.IsEnabled_Lambda([this] { return Draft.bReady && Document && !Document->Dirty() && Editable.Get(); })
			.OnClicked_Lambda([this] { Apply(); return FReply::Handled(); })
			[Studio::Label(TEXT("保存并生成"), FStyleColors::ForegroundHover)]];

		const auto Header = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).Padding(6, 0).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Font(Studio::Font(10, true)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.ToolTipText_Lambda([this] { return FText::FromString(Draft.File); })
				.Text_Lambda([this]
				{
					return FText::FromString(FPaths::GetCleanFilename(Draft.File) + (Draft.bDirty ? TEXT(" *") : TEXT("")));
				})
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SComboButton).OnGetMenuContent(this, &SDskLoadoutPanel::Selector)
				.ButtonContent()[Studio::Label(TEXT("切换条目"))]
			];

		auto Actions = SNew(SWrapBox).UseAllottedSize(true);
		for (const auto Group : {EGroup::Character, EGroup::Weapon, EGroup::Loadout})
		{
			Actions->AddSlot()[Studio::Tool("Icons.Plus", GroupTitle(Group), [this, Group] { Add(Group); })];
		}
		Actions->AddSlot()[Studio::Tool("Icons.Duplicate", TEXT("复制条目"), [this]
		{
			if (!Choice) { return; }
			const auto Copy = Draft.Add(Choice->Group, Choice->Id + TEXT("Variant"));
			Copy->Base = Choice->Base;
			Copy->Character = Choice->Character;
			Copy->Tree = Choice->Tree;
			Copy->Weapons = Choice->Weapons;
			Copy->Bindings = Choice->Bindings;
			Choice = Copy;
			Edit();
			Rebuild();
		}, TEXT("复制当前套装后可直接调整技能覆盖。复制角色时需指定匹配的基底。"))];
		Actions->AddSlot()[Studio::Tool("Icons.Delete", TEXT("移除所选"), [this]
		{
			if (!Choice) { return; }
			const auto Question = FText::Format(INVTEXT("从清单中移除 {0}？已生成的文件将保留，引用此条目的套装需要手动调整。"), FText::FromString(Choice->Id));
			if (FMessageDialog::Open(EAppMsgType::YesNo, Question) != EAppReturnType::Yes) { return; }
			Draft.Entries.Remove(Choice);
			Choice.Reset();
			Edit();
			Rebuild();
		})];

		ChildSlot
		[
			Studio::Surface(FStyleColors::Panel, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Tools]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 5)[SNew(SBox)
				.Visibility_Lambda([this] { return Draft.File.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
				[SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[Header]
					+ SVerticalBox::Slot().AutoHeight()[Actions]]]
			+ SVerticalBox::Slot().FillHeight(1)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
				[
					SNew(SBox).WidthOverride(175)
					.Visibility_Lambda([this]
					{
						return !Draft.File.IsEmpty() && GetCachedGeometry().GetLocalSize().X >= 620 ? EVisibility::Visible : EVisibility::Collapsed;
					})[SAssignNew(Navigator, SScrollBox)]
				]
				+ SHorizontalBox::Slot().FillWidth(1)
				[
					Studio::Surface(FStyleColors::Background, SAssignNew(MainScroll, SScrollBox)
						+ SScrollBox::Slot()[SAssignNew(Results, SBox)]
						+ SScrollBox::Slot()[SAssignNew(Form, SVerticalBox)], 8.f)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().MaxHeight(104).Padding(4, 6, 4, 0)
			[
				SNew(SScrollBox) + SScrollBox::Slot()
				[SNew(STextBlock).Tag(TEXT("Loadouts.Status")).Font(Studio::Font(9)).AutoWrapText(true)
					.Text_Lambda([this] { return FText::FromString(Notice); })
					.ColorAndOpacity_Lambda([this] { return bError ? FStyleColors::Warning : FStyleColors::Foreground; })]
			], 6.f)
		];
		SyncSession();
	}

	void SDskLoadoutPanel::Tick(const FGeometry& Geometry, double Now, float Delta)
	{
		SCompoundWidget::Tick(Geometry, Now, Delta);
		SyncSession();
	}

	void SDskLoadoutPanel::SyncSession()
	{
		if (!Document || Document->SessionId() == Session) { return; }
		Session = Document->SessionId();
		Draft = FDraft();
		Choice.Reset();
		Notice = TEXT("打开同目录的清单，或从当前技能集新建。预检和编辑不会写入磁盘。");
		bError = false;
		Rebuild();
	}

	bool SDskLoadoutPanel::Pending() const
	{
		return Document && Document->SessionId() == Session && Draft.bDirty;
	}

	bool SDskLoadoutPanel::CanDiscard() const
	{
		return !Pending() || FMessageDialog::Open(EAppMsgType::YesNo, INVTEXT("放弃套装清单的未保存修改？")) == EAppReturnType::Yes;
	}

	void SDskLoadoutPanel::Start()
	{
		SyncSession();
		if (!Document || !CanDiscard()) { return; }
		bError = !Draft.Start(*Document, Notice);
		if (bError) { return; }
		Notice = TEXT("已创建草稿。添加武器，再在套装中装配或覆盖技能。");
		Choice = Draft.Entries.Last();
		Rebuild();
	}

	bool SDskLoadoutPanel::OpenManifest(const FString& AbsolutePath)
	{
		SyncSession();
		if (!Document || !CanDiscard()) { return false; }
		bError = !Draft.Load(*Document, AbsolutePath, Notice);
		if (bError) { return false; }
		Choice.Reset();
		for (const auto& Entry : Draft.Entries)
		{
			if (Entry->Group != EGroup::Loadout) { continue; }
			if (!Choice) { Choice = Entry; }
			if (Entry->Id + TEXT(".dsks") == Document->EntryFile()) { Choice = Entry; break; }
		}
		Notice = TEXT("已加载清单。预检可查看每个套装的槽位来源和待写文件。");
		Rebuild();
		return true;
	}

	void SDskLoadoutPanel::Edit()
	{
		Draft.Changed();
		bError = false;
		Notice = TEXT("有未保存的清单修改，请重新预检。");
		Results->SetContent(SNullWidget::NullWidget);
	}

	bool SDskLoadoutPanel::Review()
	{
		SyncSession();
		if (!Document || !Editable.Get())
		{
			bError = true;
			Notice = TEXT("请先应用或还原尚未提交的技能修改。");
			return false;
		}
		bError = !Draft.Preview(*Document, Notice);
		if (!bError) { Notice = Draft.Overview(); }
		DrawPlan();
		MainScroll->ScrollToStart();
		return !bError;
	}

	void SDskLoadoutPanel::Apply()
	{
		if (!Draft.bReady || !Document || !Editable.Get() || Session != Document->SessionId()) { return; }
		const auto Text = FText::Format(INVTEXT("确认保存清单并生成预检列出的文件？\n{0}\n{1}\n不会删除清单中已移除的套装文件。"),
			FText::FromString(Draft.File), FText::FromString(Draft.Overview()));
		if (FMessageDialog::Open(EAppMsgType::YesNo, Text) != EAppReturnType::Yes) { return; }
		bError = !Draft.Commit(*Document, Notice);
		if (bError) { DrawPlan(); return; }
		const FString Done = Notice;
		if (Review()) { Notice = Done; }
	}

	void SDskLoadoutPanel::Add(EGroup Group)
	{
		Choice = Draft.Add(Group);
		if (Group == EGroup::Character) { Choice->Base = FPaths::GetBaseFilename(Document->EntryFile()); }
		if (Group == EGroup::Weapon) { Choice->Bindings.AddDefaulted(); }
		if (Group == EGroup::Loadout)
		{
			for (const auto& Item : Draft.Entries)
			{
				if (Item->Group == EGroup::Character) { Choice->Character = Item->Id; break; }
			}
		}
		Edit();
		Rebuild();
	}

	void SDskLoadoutPanel::Select(FItem Entry)
	{
		Choice = Entry;
		Rebuild();
	}

	void SDskLoadoutPanel::Rebuild()
	{
		Navigator->ClearChildren();
		if (!Choice && !Draft.Entries.IsEmpty()) { Choice = Draft.Entries[0]; }
		for (EGroup Group : {EGroup::Character, EGroup::Weapon, EGroup::Loadout})
		{
			Navigator->AddSlot().Padding(5, 9, 0, 4)[Studio::Label(GroupTitle(Group), FStyleColors::Foreground, 9, true)];
			for (const auto& Item : Draft.Entries)
			{
				if (Item->Group != Group) { continue; }
				Navigator->AddSlot().Padding(0, 1)
				[Studio::Surface(Item == Choice ? FStyleColors::SelectParent : FStyleColors::Panel,
					Studio::Click(SNew(STextBlock).Font(Studio::Font()).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.Text_Lambda([Item] { return FText::FromString(Item->Id); }),
						[this, Item] { Select(Item); }, Item->Id, FMargin(7, 5)))];
			}
		}
		DrawForm();
		DrawPlan();
		MainScroll->ScrollToStart();
	}

	TSharedRef<SWidget> SDskLoadoutPanel::Manifests()
	{
		FMenuBuilder Menu(true, nullptr);
		if (Document && !Document->Root().IsEmpty())
		{
			TArray<FString> Names;
			IFileManager::Get().FindFiles(Names, *(Document->Root() / TEXT("*.loadouts.json")), true, false);
			Names.Sort();
			for (const auto& Name : Names)
			{
				const FString Path = Document->Root() / Name;
				Menu.AddMenuEntry(FText::FromString(Name), FText::FromString(Path), {},
					FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this, Path] { OpenManifest(Path); })));
			}
			if (!Names.Num()) { Menu.AddWidget(Studio::Label(TEXT("当前目录中没有清单")), FText::GetEmpty()); }
		}
		return Menu.MakeWidget();
	}

	TSharedRef<SWidget> SDskLoadoutPanel::Selector()
	{
		FMenuBuilder Menu(true, nullptr);
		for (auto Item : Draft.Entries)
		{
			Menu.AddMenuEntry(FText::FromString(GroupTitle(Item->Group) + TEXT("  /  ") + Item->Id), {}, {},
				FUIAction(FExecuteAction::CreateSP(SharedThis(this), &SDskLoadoutPanel::Select, Item)));
		}
		return Menu.MakeWidget();
	}
}
