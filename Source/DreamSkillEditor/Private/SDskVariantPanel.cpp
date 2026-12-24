// Copyright DreamMoon. All Rights Reserved.

#include "SDskVariantPanel.h"
#include "DskSlate.h"
#include "DskVariantNumbers.h"
#include "Misc/MessageDialog.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWrapBox.h"

namespace UE::DreamSkill::Editor
{
	void SDskVariantPanel::Construct(const FArguments& Args)
	{
		Document = Args._Workspace;
		Selection = Args._Selection;
		CanCreate = Args._CanCreate;
		OnCreated = Args._OnCreated;
		const auto Font = FCoreStyle::GetDefaultFontStyle("Mono", 10);
		const auto NameInput = [this](TSharedPtr<SEditableTextBox>& Box)
		{
			return SNew(SBox).MinDesiredWidth(124).MaxDesiredWidth(260)
				[SAssignNew(Box, SEditableTextBox).SelectAllTextWhenFocused(true)
					.OnTextChanged_Lambda([this](const FText&) { if (!bFilling) { InvalidatePreview(); } })];
		};
		ChildSlot
		[
			Studio::Surface(FStyleColors::Panel, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Font(Studio::Font(11, true)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.ColorAndOpacity(FStyleColors::AccentBlue).Text_Lambda([this]
					{
						if (Base.Slot.IsNone()) { return INVTEXT("选择一个动作作为派生起点"); }
						return FText::FromString(Base.BaseSet + TEXT("  /  ") + Base.Slot.ToString() + TEXT("    ·    ") +
							Base.Parent + TEXT(".dsk") + (bEdited ? TEXT("  *") : TEXT("")));
					})
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[Studio::Tool("Icons.Refresh", TEXT("从当前动作读取"), [this]
				{
					if (HasPending() && FMessageDialog::Open(EAppMsgType::YesNo,
						INVTEXT("放弃未创建的变体草稿，改用当前动作？")) != EAppReturnType::Yes) { return; }
					ReadSelection();
				}, TEXT("读取当前动作所属的技能及其继承链"))]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
			[
				SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6, 4))
				+ SWrapBox::Slot().VAlign(VAlign_Center)[Studio::Label(TEXT("变体 ID"))]
				+ SWrapBox::Slot()[NameInput(SkillId)]
				+ SWrapBox::Slot().VAlign(VAlign_Center)[Studio::Label(TEXT("新技能集 ID"))]
				+ SWrapBox::Slot()[NameInput(SetId)]
				+ SWrapBox::Slot().VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this] { return Request.bInheritPreview ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState Value)
					{
						Request.bInheritPreview = Value == ECheckBoxState::Checked;
						InvalidatePreview();
					}).ToolTipText(INVTEXT("原技能集拥有角色配置时，新增一个继承其预览资源的配置文件。"))
					[Studio::Label(TEXT("继承角色预览"))]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 7)
			[
				SNew(STextBlock).Font(Studio::Font(9)).AutoWrapText(true)
					.Text(INVTEXT("勾选要独立修改的完整成员。未勾选的成员继续继承。覆盖模板调用会固定当前展开值。新套装复制全部槽位，仅替换所选槽位。"))
			]
			+ SVerticalBox::Slot().FillHeight(1)
			[
				SNew(SSplitter)
				+ SSplitter::Slot().Value(.28f)
				[SAssignNew(Members, SScrollBox)]
				+ SSplitter::Slot().Value(.72f)
				[
					SNew(SSplitter).Orientation(Orient_Vertical)
					+ SSplitter::Slot().Value(.55f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight().Padding(2, 3)
						[
							SNew(STextBlock).Font(Studio::Font(9, true)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
							.Text_Lambda([this]
							{
								if (!Base.Members.IsValidIndex(Current)) { return INVTEXT("覆盖内容"); }
								const auto& Item = Base.Members[Current];
								return FText::FromString(Item.Source + (Request.Replacements.Contains(Item.Name)
									? TEXT("    ·    覆盖内容，可直接编辑") : TEXT("    ·    继承，只读")));
							})
						]
						+ SVerticalBox::Slot().AutoHeight()
						[SAssignNew(NumericFields, SScrollBox).Orientation(Orient_Horizontal)]
						+ SVerticalBox::Slot().FillHeight(1)
						[
							SAssignNew(Editor, SMultiLineEditableTextBox).Font(Font).AutoWrapText(false)
							.IsReadOnly_Lambda([this] { return !Base.Members.IsValidIndex(Current) ||
								!Request.Replacements.Contains(Base.Members[Current].Name); })
							.OnTextChanged_Lambda([this](const FText& Text)
							{
								if (bFilling || !Base.Members.IsValidIndex(Current)) { return; }
								if (auto* Value = Request.Replacements.Find(Base.Members[Current].Name))
								{
									*Value = Text.ToString();
									InvalidatePreview();
								}
							})
						]
					]
					+ SSplitter::Slot().Value(.45f)
					[
						SNew(SVerticalBox)
						.Visibility_Lambda([this]
						{
							const bool bEditing = Base.Members.IsValidIndex(Current) && Request.Replacements.Contains(Base.Members[Current].Name);
							return Plan.Ready() || bEditing ? EVisibility::Visible : EVisibility::Collapsed;
						})
						+ SVerticalBox::Slot().AutoHeight().Padding(2, 3)
						[SNew(STextBlock).Font(Studio::Font(9, true)).Text_Lambda([this]
						{
							return Plan.Ready() ? INVTEXT("预检通过    ·    修改对照与待创建文件") : INVTEXT("母版展开值    ·    只读");
						})]
						+ SVerticalBox::Slot().FillHeight(1)
						[SAssignNew(Comparison, SMultiLineEditableTextBox).Font(Font).IsReadOnly(true).AutoWrapText(false)]
					]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(INVTEXT("预检变体")).IsEnabled_Lambda([this] { return CurrentSource(); })
					.OnClicked_Lambda([this] { Preview(); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(5, 0)
				[
					SNew(SButton).Text(INVTEXT("创建并打开"))
					.ToolTipText(INVTEXT("在当前目录创建新 .dsk、派生 .dsks 和可选预览配置，保留现有文件。"))
					.IsEnabled_Lambda([this] { return Plan.Ready() && CurrentSource() && CanCreate.Get(true); })
					.OnClicked_Lambda([this] { Create(); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Font(Studio::Font(9)).AutoWrapText(true)
					.ColorAndOpacity_Lambda([this]() -> FSlateColor { return bSuccess ? FStyleColors::AccentGreen : FStyleColors::Foreground; })
					.Text_Lambda([this]
					{
						if (bEdited && !CurrentSource()) { return INVTEXT("当前来源已改变。保留了变体草稿，请重新读取。"); }
						if (!CanCreate.Get(true)) { return INVTEXT("请先应用其他面板的待提交修改。"); }
						return FText::FromString(Message);
					})
				]
			], FMargin(8))
		];
	}

	void SDskVariantPanel::Tick(const FGeometry& Geometry, double Now, float Delta)
	{
		SCompoundWidget::Tick(Geometry, Now, Delta);
		if (bRefreshNumbers && !NumericFields->HasFocusedDescendants()) { BuildNumbers(); }
		const auto Doc = Document.Pin();
		if (!Doc || bEdited) { return; }
		if (Doc->SessionId() != LastSession || Doc->Set().Fingerprint != LastVersion || Selection.Get() != LastState)
		{
			ReadSelection();
		}
	}

	bool SDskVariantPanel::CurrentSource() const
	{
		const auto Doc = Document.Pin();
		return Doc && Base.Matches(*Doc);
	}

	void SDskVariantPanel::ResetDraft()
	{
		TGuardValue<bool> Writing(bFilling, true);
		Current = INDEX_NONE;
		LastSession.Invalidate();
		LastVersion.Reset();
		LastState = NAME_None;
		bEdited = bSuccess = false;
		Request = {};
		Base = {};
		Plan = {};
		Message.Reset();
		Members->ClearChildren();
		NumericFields->ClearChildren();
		bRefreshNumbers = false;
		Editor->SetText(FText::GetEmpty());
		Comparison->SetText(FText::GetEmpty());
		SkillId->SetText(FText::GetEmpty());
		SetId->SetText(FText::GetEmpty());
	}

	void SDskVariantPanel::ReadSelection()
	{
		ResetDraft();
		const auto Doc = Document.Pin();
		if (!Doc) { return; }
		LastSession = Doc->SessionId();
		LastVersion = Doc->Set().Fingerprint;
		LastState = Selection.Get();
		if (!Base.Inspect(*Doc, LastState, Message)) { return; }

		TGuardValue<bool> Writing(bFilling, true);
		SkillId->SetText(FText::FromString(Base.Parent + TEXT("Variant")));
		SetId->SetText(FText::FromString(Base.BaseSet + TEXT("Variant")));
		int32 Focus = 0;
		for (int32 Index = 0; Index < Base.Members.Num(); ++Index)
		{
			const auto& Item = Base.Members[Index];
			if (Item.Kind == Lang::ENodeKind::Action && FName(*Item.Name) == Base.Action) { Focus = Index; }
			Members->AddSlot().Padding(0, 1)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2, 0)
				[
					SNew(SCheckBox).ToolTipText(INVTEXT("勾选覆盖，取消勾选恢复继承。"))
					.IsChecked_Lambda([this, Name = Item.Name]
					{
						return Request.Replacements.Contains(Name) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([this, Index](ECheckBoxState State) { ToggleMember(Index, State == ECheckBoxState::Checked); })
				]
				+ SHorizontalBox::Slot().FillWidth(1)
				[
					Studio::Click(SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[SNew(STextBlock).Font(Studio::Font(10, true)).Text(FText::FromString(Item.Label))
							.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
							.ColorAndOpacity_Lambda([this, Index]() -> FSlateColor { return Current == Index ? FStyleColors::AccentBlue : FStyleColors::ForegroundHeader; })]
						+ SVerticalBox::Slot().AutoHeight()[Studio::Label(Item.Source, FStyleColors::Foreground, 9)],
						[this, Index] { SelectMember(Index); }, Item.Source, FMargin(5, 4))
				]
			];
		}
		SelectMember(Focus);
	}

	void SDskVariantPanel::SelectMember(int32 Index)
	{
		if (!Base.Members.IsValidIndex(Index)) { return; }
		TGuardValue<bool> Writing(bFilling, true);
		Current = Index;
		const auto& Item = Base.Members[Current];
		const FString* Edit = Request.Replacements.Find(Item.Name);
		Editor->SetText(FText::FromString(Edit ? *Edit : Item.Value));
		BuildNumbers();
		if (!Plan.Ready()) { Comparison->SetText(FText::FromString(Item.Value)); }
	}

	void SDskVariantPanel::BuildNumbers()
	{
		bRefreshNumbers = false;
		NumericFields->ClearChildren();
		if (!Base.Members.IsValidIndex(Current)) { return; }
		const auto& Item = Base.Members[Current];
		const auto* Edit = Request.Replacements.Find(Item.Name);
		if (!Edit) { return; }
		for (const auto& Field : Variants::Numbers(Item, *Edit))
		{
			FString Label = Field.Name;
			if (Label == TEXT("Duration")) { Label = TEXT("时长"); }
			else if (Label == TEXT("Radius")) { Label = TEXT("半径"); }
			else if (Label == TEXT("Power")) { Label = TEXT("威力"); }
			else if (Label == TEXT("Speed")) { Label = TEXT("速度"); }
			NumericFields->AddSlot().Padding(2, 3, 9, 4)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 5, 0)[Studio::Label(Label)]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(78)
					[
						SNew(SEditableTextBox).SelectAllTextWhenFocused(true).ClearKeyboardFocusOnCommit(true)
							.Text(FText::FromString(Field.Digits))
							.ToolTipText(FText::FromString(Field.Name + TEXT("    ·    输入数值并按回车，保留原单位")))
							.OnTextChanged_Lambda([this](const FText&) { if (!bFilling) { InvalidatePreview(); } })
							.OnTextCommitted_Lambda([this, Index = Current, Field](const FText& Input, ETextCommit::Type How)
							{
								if (bFilling || Current != Index || !Base.Members.IsValidIndex(Index) || How == ETextCommit::OnCleared) { return; }
								const auto& Target = Base.Members[Index];
								auto* Block = Request.Replacements.Find(Target.Name);
								if (!Block || Input.ToString() == Field.Digits) { return; }
								FString Error;
								if (!Variants::SetDigits(Target, *Block, Field, Input.ToString(), Error))
								{
									InvalidatePreview();
									Message = Error;
									return;
								}
								TGuardValue<bool> Writing(bFilling, true);
								Editor->SetText(FText::FromString(*Block));
								InvalidatePreview();
							})
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)[Studio::Label(Field.Unit)]
			];
		}
	}

	void SDskVariantPanel::ToggleMember(int32 Index, bool Enable)
	{
		if (!Base.Members.IsValidIndex(Index)) { return; }
		const auto& Item = Base.Members[Index];
		if (Enable) { Request.Replacements.Add(Item.Name, Item.Value); }
		else
		{
			const auto* Old = Request.Replacements.Find(Item.Name);
			if (Old && !Old->Equals(Item.Value, ESearchCase::CaseSensitive) &&
				FMessageDialog::Open(EAppMsgType::YesNo, INVTEXT("移除覆盖并放弃此成员的修改？")) != EAppReturnType::Yes) { return; }
			Request.Replacements.Remove(Item.Name);
		}
		InvalidatePreview();
		SelectMember(Index);
	}

	void SDskVariantPanel::InvalidatePreview()
	{
		bEdited = true;
		bRefreshNumbers = true;
		bSuccess = false;
		Plan = {};
		Message = FString::Printf(TEXT("已选 %d 个覆盖，预检不会写入文件。"), Request.Replacements.Num());
		if (Base.Members.IsValidIndex(Current)) { Comparison->SetText(FText::FromString(Base.Members[Current].Value)); }
	}

	void SDskVariantPanel::Preview()
	{
		const auto Doc = Document.Pin();
		if (!Doc) { return; }
		Request.SkillId = SkillId->GetText().ToString().TrimStartAndEnd();
		Request.SetId = SetId->GetText().ToString().TrimStartAndEnd();
		bSuccess = Plan.Prepare(*Doc, Base, Request, Message);
		if (!bSuccess) { SelectMember(Current); return; }
		Message = FString::Printf(TEXT("即将新增 %d 个文件，覆盖 %d 个成员。"), Plan.PreviewSource().IsEmpty() ? 2 : 3, Request.Replacements.Num());
		FString Report = Plan.Review() + TEXT("\n") + Request.SkillId + TEXT(".dsk\n") + Plan.SkillSource() + TEXT("\n") + Request.SetId + TEXT(".dsks\n") + Plan.SetSource();
		if (!Plan.PreviewSource().IsEmpty()) { Report += TEXT("\n") + Request.SetId + TEXT(".preview.json\n") + Plan.PreviewSource(); }
		Comparison->SetText(FText::FromString(Report));
	}

	void SDskVariantPanel::Create()
	{
		const auto Doc = Document.Pin();
		if (!Doc || !CanCreate.Get(true)) { return; }
		FString Path;
		if (!Plan.Install(*Doc, Path, Message))
		{
			bSuccess = false;
			Plan = {};
			SelectMember(Current);
			return;
		}
		const FName State(*(Base.Slot.ToString() + TEXT(".") + Base.Action.ToString()));
		ResetDraft();
		Message = TEXT("已创建  ") + Path;
		OnCreated.ExecuteIfBound(Path, State);
	}
}
