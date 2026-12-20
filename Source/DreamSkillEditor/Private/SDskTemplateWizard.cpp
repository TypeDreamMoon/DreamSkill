// Copyright DreamMoon. All Rights Reserved.

#include "SDskTemplateWizard.h"
#include "DesktopPlatformModule.h"
#include "DskSlate.h"
#include "Engine/SkeletalMesh.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDesktopPlatform.h"
#include "Misc/Paths.h"
#include "SDskPreview.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"

namespace UE::DreamSkill::Editor
{
	namespace TemplateUI
	{
		static TSharedRef<SWidget> Paragraph(const FString& Value, FSlateColor Tint = FStyleColors::Foreground)
		{
			return SNew(STextBlock).Text(FText::FromString(Value)).Font(Studio::Font(10))
				.ColorAndOpacity(Tint).AutoWrapText(true).WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping);
		}

		static TSharedRef<SWidget> Section(FName Icon, const FString& Title)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Studio::Icon(Icon, FStyleColors::AccentBlue)]
				+ SHorizontalBox::Slot().FillWidth(1).Padding(7, 0)[Studio::Label(Title, FStyleColors::ForegroundHeader, 11, true)];
		}
	}

	void SDskTemplateWizard::Construct(const FArguments& Args)
	{
		CanCreate = Args._CanCreate;
		OnCreated = Args._OnCreated;
		OnCancel = Args._OnCancel;
		ProjectTemplates = Args._ProjectTemplates;
		Options.ParentFolder = Args._ParentFolder.IsEmpty()
			? FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("DreamSource/Skill")) : Args._ParentFolder;
		ChildSlot
		[
			Studio::Surface(FStyleColors::Panel, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				Studio::Surface(FStyleColors::Header, SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[Studio::Label(TEXT("新建技能集"), FStyleColors::ForegroundHeader, 14, true)]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[SNew(STextBlock).Text(INVTEXT("01   选择模板")).Font(Studio::Font(10, true))
					.ColorAndOpacity_Lambda([this] { return bReview ? FStyleColors::Foreground : FStyleColors::AccentBlue; })]
				+ SHorizontalBox::Slot().AutoWidth().Padding(12, 0).VAlign(VAlign_Center)
				[Studio::Label(TEXT("→"), FStyleColors::Foreground)]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[SNew(STextBlock).Text(INVTEXT("02   核对与装配")).Font(Studio::Font(10, true))
					.ColorAndOpacity_Lambda([this] { return bReview ? FStyleColors::AccentBlue : FStyleColors::Foreground; })],
				FMargin(18, 13))
			]
			+ SVerticalBox::Slot().FillHeight(1)[SAssignNew(Page, SBox)]
			+ SVerticalBox::Slot().AutoHeight()[Footer()])
		];
		Discover();
	}

	void SDskTemplateWizard::Discover()
	{
		Templates::Discover(Items, Issues, ProjectTemplates);
		Category.Reset();
		Selected = INDEX_NONE;
		Page->SetContent(Library());
		Filter();
	}

	TSharedRef<SWidget> SDskTemplateWizard::Library()
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(14, 12)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SNew(SSearchBox).Tag(TEXT("Wizard.Search")).HintText(INVTEXT("搜索名称、标签或说明"))
						.InitialText(FText::FromString(Query)).DelayChangeNotificationsWhileTyping(false)
						.OnTextChanged_Lambda([this](const FText& Value) { Query = Value.ToString(); Filter(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)
				[
					SNew(SComboButton).OnGetMenuContent(this, &SDskTemplateWizard::Categories)
					.ButtonContent()
					[
						SNew(SBox).WidthOverride(94)
						[SNew(STextBlock).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
							.Text_Lambda([this] { return Category.IsEmpty() ? INVTEXT("全部分类") : FText::FromString(Category); })]
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)
				[
					SNew(SCheckBox).Tag(TEXT("Wizard.Project"))
						.IsChecked(bProjectOnly ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
						.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bProjectOnly = State == ECheckBoxState::Checked; Filter(); })
						[Studio::Label(TEXT("仅项目模板"))]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(5, 0, 0, 0)
				[Studio::Tool("Icons.Refresh", {}, [this] { Discover(); }, TEXT("重新扫描模板并恢复默认命名"))]
			]
			+ SVerticalBox::Slot().FillHeight(1)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(.31f)
				[Studio::Surface(FStyleColors::Recessed, SAssignNew(Cards, SScrollBox), FMargin(8))]
				+ SHorizontalBox::Slot().FillWidth(.69f)
				[SAssignNew(DetailHost, SBox).Clipping(EWidgetClipping::ClipToBounds)]
			];
	}

	TSharedRef<SWidget> SDskTemplateWizard::Categories()
	{
		FMenuBuilder Menu(true, nullptr);
		TArray<FString> Names{FString()};
		for (const auto& Item : Items) { Names.AddUnique(Item.Category); }
		for (const FString& Name : Names)
		{
			Menu.AddMenuEntry(Name.IsEmpty() ? INVTEXT("全部分类") : FText::FromString(Name), FText::GetEmpty(), FSlateIcon(),
				FUIAction(FExecuteAction::CreateSPLambda(this, [this, Name] { Category = Name; Filter(); })));
		}
		return Menu.MakeWidget();
	}

	void SDskTemplateWizard::Filter()
	{
		Cards->ClearChildren();
		Cards->ScrollToStart();
		TArray<int32> Matches;
		for (int32 I = 0; I < Items.Num(); ++I)
		{
			const auto& Item = Items[I];
			if ((bProjectOnly && !Item.bProject) || (!Category.IsEmpty() && Category != Item.Category) || !Item.Matches(Query.TrimStartAndEnd())) { continue; }
			Matches.Add(I);
			const bool bMissing = !Item.Missing.IsEmpty();
			const FString Origin = Item.bProject ? TEXT("项目") : TEXT("内置");
			auto Button = Studio::Click(SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[Studio::Label(Item.Title, FStyleColors::ForegroundHeader, 11, true)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)
				[Studio::Label(Origin + TEXT("   /   ") + Item.Category + (bMissing ? TEXT("   ·   缺少依赖") : TEXT("")),
					bMissing ? FStyleColors::Warning : FStyleColors::Foreground, 9)],
				[this, I] { Select(I); }, Item.Description, FMargin(12, 10));
			Button->SetTag(FName(*(TEXT("Wizard.Item.") + Item.Id)));
			Cards->AddSlot().Padding(0, 0, 0, 5)
			[
				SNew(SBorder).BorderImage(&Studio::Round).Padding(FMargin(3, 0, 0, 0))
					.BorderBackgroundColor_Lambda([this, I] { return Selected == I ? FStyleColors::AccentBlue : FStyleColors::Panel; })
					[SNew(SBorder).BorderImage(&Studio::Round).Padding(0)
						.BorderBackgroundColor_Lambda([this, I] { return Selected == I ? FStyleColors::SelectParent : FStyleColors::Panel; })[Button]]
			];
		}
		if (Matches.IsEmpty())
		{
			Cards->AddSlot().Padding(8)[TemplateUI::Paragraph(TEXT("没有匹配的模板。"))];
		}
		for (const FString& Issue : Issues)
		{
			Cards->AddSlot().Padding(8, 5)[TemplateUI::Paragraph(Issue, FStyleColors::Warning)];
		}
		if (!Matches.Contains(Selected) || Selected == INDEX_NONE) { Select(Matches.IsEmpty() ? INDEX_NONE : Matches[0]); }
	}

	void SDskTemplateWizard::Select(int32 Index)
	{
		Error.Reset();
		if (!Items.IsValidIndex(Index))
		{
			Selected = INDEX_NONE;
			DetailHost->SetContent(SNew(SBox).Padding(24).VAlign(VAlign_Center)
				[TemplateUI::Paragraph(TEXT("请调整搜索条件，或在 DreamSource/SkillTemplates 下添加项目模板，再刷新列表。"))]);
			return;
		}
		if (Index != Selected)
		{
			Selected = Index;
			Options.SetId = Items[Index].SetId;
			Options.SkillId = Items[Index].SkillId;
			Pose.Reset();
		}
		DetailHost->SetContent(Details());
	}

	TSharedRef<SWidget> SDskTemplateWizard::Field(const TCHAR* Caption, FName WidgetTag, FString& Value, bool bFolder)
	{
		auto Row = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[SNew(SBox).WidthOverride(84)[Studio::Label(Caption, FStyleColors::Foreground)]]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SEditableTextBox).Tag(WidgetTag).Padding(FMargin(7, 5))
					.Text_Lambda([&Value] { return FText::FromString(Value); })
					.OnTextChanged_Lambda([this, &Value](const FText& Text) { Value = Text.ToString(); Error.Reset(); })
			];
		if (bFolder)
		{
			Row->AddSlot().AutoWidth().Padding(5, 0, 0, 0)
				[Studio::Tool("Icons.FolderOpen", {}, [this] { Browse(); }, TEXT("选择父目录"))];
		}
		return Row;
	}

	void SDskTemplateWizard::Browse()
	{
		auto* Desktop = FDesktopPlatformModule::Get();
		if (!Desktop) { Error = TEXT("无法打开目录选择器，请手动输入父目录。"); return; }
		FString Chosen;
		const void* Parent = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(SharedThis(this));
		if (Desktop->OpenDirectoryDialog(Parent, TEXT("技能集的父目录"), Options.ParentFolder, Chosen))
		{
			Options.ParentFolder = FPaths::ConvertRelativePathToFull(Chosen);
			Error.Reset();
		}
	}

	TSharedRef<SWidget> SDskTemplateWizard::Details()
	{
		const auto& Item = Items[Selected];
		const bool bReady = Item.Missing.IsEmpty();
		const FString Dependencies = Item.Requires.IsEmpty() ? TEXT("无额外依赖") : FString::Join(Item.Requires, TEXT("、"));
		auto Body = SNew(SScrollBox);
		Body->AddSlot()[Studio::Label(Item.Title, FStyleColors::ForegroundHeader, 17, true)];
		Body->AddSlot().Padding(0, 7)[TemplateUI::Paragraph(Item.Description)];
		Body->AddSlot()[TemplateUI::Paragraph(FString::Join(Item.Tags, TEXT("    ·    ")), FStyleColors::AccentBlue)];
		Body->AddSlot().Padding(0, 16)
		[
			Studio::Surface(FStyleColors::Recessed, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[TemplateUI::Section("Icons.FolderOpen", TEXT("名称与位置"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)[Field(TEXT("技能集标识"), TEXT("Wizard.Set"), Options.SetId)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)[Field(TEXT("技能标识"), TEXT("Wizard.Skill"), Options.SkillId)]
			+ SVerticalBox::Slot().AutoHeight()[Field(TEXT("父目录"), TEXT("Wizard.Folder"), Options.ParentFolder, true)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 9, 0, 0)
			[SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground)
				.AutoWrapText(true).WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping)
				.Text_Lambda([this] { return FText::FromString(TEXT("新建目录    ") + (Options.ParentFolder / Options.SetId)); })],
			14, true)
		];
		Body->AddSlot()[TemplateUI::Section("Icons.Link", TEXT("来源与依赖"))];
		Body->AddSlot().Padding(0, 8)[TemplateUI::Paragraph(Item.Manifest)];
		Body->AddSlot()[TemplateUI::Paragraph(bReady ? Dependencies : TEXT("缺少    ") + FString::Join(Item.Missing, TEXT("、")),
			bReady ? FStyleColors::AccentGreen : FStyleColors::Warning)];
		return SNew(SBox).Padding(FMargin(18, 8, 14, 12))[Body];
	}

	void SDskTemplateWizard::Review()
	{
		if (bReview || !Items.IsValidIndex(Selected) || !Items[Selected].Missing.IsEmpty()) { return; }
		Templates::FPreview Next;
		if (!Templates::Preview(Items[Selected], Options, Next, Error)) { return; }
		if (Draft.State != Next.State || !Draft.Sources.OrderIndependentCompareEqual(Next.Sources)) { Pose.Reset(); }
		Draft = MoveTemp(Next);
		bReview = true;
		Page->SetContent(ReviewPage());
	}

	TSharedRef<SWidget> SDskTemplateWizard::ReviewPage()
	{
		const auto& Action = Draft.Action;
		auto Body = SNew(SScrollBox);
		const FString Heading = Items[Selected].Title + TEXT("    /    ") + Draft.State.ToString();
		Body->AddSlot().Padding(0, 0, 0, 5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[TemplateUI::Section("Icons.Check", Heading)]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Label(Action.bInstant ? TEXT("瞬时") :
				FString::Printf(TEXT("%d ms    ·    %d 个片段"), Action.DurationMs, Action.Clips.Num()), FStyleColors::AccentBlue)]
		];
		Body->AddSlot().Padding(0, 1, 0, 8)[TemplateUI::Paragraph(FPaths::GetPath(Draft.SetPath))];
		TArray<FString> Names;
		Draft.Sources.GetKeys(Names);
		Names.Sort();
		for (const FString& Name : Names)
		{
			Body->AddSlot().Padding(0, 1)
			[
				SNew(SExpandableArea).InitiallyCollapsed(true).AllowAnimatedTransition(false)
					.BorderBackgroundColor(FStyleColors::Header).BodyBorderBackgroundColor(FStyleColors::Recessed)
					.HeaderPadding(FMargin(8, 5)).Padding(10)
					.HeaderContent()[Studio::Label(Name, FStyleColors::ForegroundHeader, 10, true)]
					.BodyContent()[TemplateUI::Paragraph(Draft.Sources.FindChecked(Name))]
			];
		}
		if (!Draft.Bindings.IsEmpty())
		{
			Body->AddSlot().Padding(0, 7, 0, 0)[TemplateUI::Paragraph(TEXT("运行时需绑定    ") + FString::Join(Draft.Bindings, TEXT("、")), FStyleColors::AccentOrange)];
		}
		if (!Pose) { Pose = SNew(SDskPreview); }
		const bool bShowClips = Draft.Plan.Layers.Num() > 1 || Action.Clips.ContainsByPredicate([](const auto& Clip)
		{
			return Clip.Track == TEXT("audio") || Clip.Track == TEXT("vfx");
		});
		TSharedPtr<SWidget> Bindings;
		if (bShowClips) { Bindings = Pose->BindingPanel(); }
		Pose->ConfigureTemplate(Draft);
		auto Clear = Studio::Tool("Icons.Refresh", TEXT("清空预览"), [this]
		{
			Pose.Reset();
			Error.Reset();
			Page->SetContent(ReviewPage());
		}, TEXT("清除网格、动画与片段绑定"));
		Clear->SetTag(TEXT("Wizard.Clear"));
		Body->AddSlot().Padding(0, 13, 0, 3)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[TemplateUI::Section("Icons.Play", TEXT("入口动作预览    ·    可选"))]
			+ SHorizontalBox::Slot().AutoWidth()[Clear]
		];
		Body->AddSlot().Padding(0, 0, 0, 8)
			[TemplateUI::Paragraph(TEXT("选取资源后，工作区将自动装配并保存预览引用到 ") + Options.SetId + TEXT(".dskbindings.json。运行时仍需单独绑定。"))];
		Body->AddSlot()[SNew(SBox).HeightOverride(278.f)[Pose.ToSharedRef()]];
		if (Action.DurationMs > 0)
		{
			Body->AddSlot().Padding(8, 6)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Studio::Label(TEXT("0 ms"))]
				+ SHorizontalBox::Slot().FillWidth(1).Padding(10, 0)
				[
					SNew(SSlider).Value(.5f).SliderHandleColor(FStyleColors::AccentBlue)
						.OnValueChanged_Lambda([this](float Value) { Pose->Sample(FMath::RoundToInt(Draft.Action.DurationMs * Value)); })
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[Studio::Label(FString::Printf(TEXT("%d ms"), Action.DurationMs))]
			];
		}
		if (Bindings)
		{
			Body->AddSlot().Padding(0, 4)[TemplateUI::Section("Icons.Link", TEXT("按片段装配"))];
			Body->AddSlot()[SNew(SBox).HeightOverride(165.f)[Bindings.ToSharedRef()]];
		}
		return SNew(SBox).Padding(FMargin(18, 10))[Body];
	}

	void SDskTemplateWizard::Create()
	{
		if (!bReview || bCreated || !Pose || !Items.IsValidIndex(Selected)) { return; }
		Error.Reset();
		if (CanCreate.IsBound() && !CanCreate.Execute(Error)) { return; }
		FDskTemplateAssets Assets;
		if (!Pose->CaptureTemplateAssets(Assets, Error)) { return; }
		Templates::FPreview Result;
		if (!Templates::Create(Items[Selected], Options, Result, Error, &Draft)) { return; }
		bCreated = true;
		OnCreated.ExecuteIfBound(Result.SetPath, Result.State, Assets);
	}

	TSharedRef<SWidget> SDskTemplateWizard::Footer()
	{
		auto ReviewButton = Studio::Tool("Icons.Check", TEXT("校验并预览"), [this] { Review(); }, TEXT("在内存中编译，检查路径、声明和引用"), FStyleColors::ForegroundHover);
		ReviewButton->SetTag(TEXT("Wizard.Review"));
		auto CreateButton = Studio::Tool("Icons.Plus", TEXT("创建并打开"), [this] { Create(); }, TEXT("将已核对的文件写入新目录"), FStyleColors::ForegroundHover);
		CreateButton->SetTag(TEXT("Wizard.Create"));
		auto Back = Studio::Tool(NAME_None, TEXT("上一步"), [this]
		{
			bReview = false;
			Page->SetContent(Library());
			Filter();
			Select(Selected);
		});
		Back->SetTag(TEXT("Wizard.Back"));
		return Studio::Surface(FStyleColors::Header, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox).MaxDesiredHeight(72.f)
					.Visibility_Lambda([this] { return Error.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
					[SNew(SScrollBox) + SScrollBox::Slot().Padding(0, 0, 0, 8)
						[SNew(STextBlock).AutoWrapText(true).WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping)
							.ColorAndOpacity(FStyleColors::Error).Text_Lambda([this] { return FText::FromString(Error); })]]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
					[SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground)
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text_Lambda([this]
						{
							return bReview ? INVTEXT("校验通过，展开文件可查看源码") : INVTEXT("预览不会写入磁盘");
						})]
				+ SHorizontalBox::Slot().AutoWidth()
					[Studio::Tool(NAME_None, TEXT("取消"), [this] { OnCancel.ExecuteIfBound(); })]
				+ SHorizontalBox::Slot().AutoWidth()
					[SNew(SBox).Visibility_Lambda([this] { return bReview ? EVisibility::Visible : EVisibility::Collapsed; })[Back]]
				+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)
				[
					SNew(SBox).IsEnabled_Lambda([this] { return !bCreated && Items.IsValidIndex(Selected) && Items[Selected].Missing.IsEmpty(); })
					[Studio::Surface(FStyleColors::Primary, SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth()
							[SNew(SBox).Visibility_Lambda([this] { return bReview ? EVisibility::Collapsed : EVisibility::Visible; })[ReviewButton]]
						+ SHorizontalBox::Slot().AutoWidth()
							[SNew(SBox).Visibility_Lambda([this] { return bReview ? EVisibility::Visible : EVisibility::Collapsed; })[CreateButton]],
						FMargin(7, 3), true)]
				]
			], FMargin(16, 10));
	}
}
