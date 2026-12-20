// Copyright DreamMoon. All Rights Reserved.

#include "SDskBatch.h"

#include "DskSlate.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskBatch::Command(FName ButtonId, FString Caption, TFunction<void()> Fn)
	{
		auto Button = SNew(SButton).Tag(ButtonId).ContentPadding(FMargin(9, 4)).HAlign(HAlign_Center)
			.OnClicked_Lambda([Fn = MoveTemp(Fn)] { Fn(); return FReply::Handled(); })
			[Studio::Label(Caption)];
		return Button;
	}

	void SDskBatch::Construct(const FArguments& Args)
	{
		OnChanged = Args._OnChanged;
		CanEdit = Args._CanEdit;
		auto ReviewButton = [this](FName ButtonId, FString Title, Batch::EOperation Op)
		{
			return Command(ButtonId, Title, [this, Op] { Review(Op); });
		};
		auto Changed = [this](const FText&) { InvalidatePlan(); };
		auto SetSelection = [this](bool bAll)
		{
			if (!Current()) { return; }
			Selection.Clips.Reset();
			if (bAll)
			{
				for (const auto& Clip : Document->FindAction(Selection.State)->Clips) { Selection.Clips.Add(Clip.StableId); }
			}
			UpdateCount();
			InvalidatePlan();
		};
		auto Source = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().VAlign(VAlign_Center)[Studio::Label(TEXT("源片段"), FStyleColors::ForegroundHeader, 10, true)]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool(NAME_None, TEXT("全选"), [SetSelection] { SetSelection(true); })]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool(NAME_None, TEXT("清空"), [SetSelection] { SetSelection(false); })]
			]
			+ SVerticalBox::Slot()[SAssignNew(Clips, SScrollBox)];
		auto Destinations = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(3, 5)[Studio::Label(TEXT("粘贴目标  ·  可多选"), FStyleColors::ForegroundHeader, 10, true)]
			+ SVerticalBox::Slot()[SAssignNew(Targets, SScrollBox)];
		ChildSlot
		[
			Studio::Surface(FStyleColors::Background, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(2, 3, 2, 9)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Label(TEXT("批量编辑"), FStyleColors::AccentBlue, 11, true)]
				+ SHorizontalBox::Slot().Padding(14, 0)[SAssignNew(Summary, STextBlock).Font(Studio::Font(10, true))]
			]
			+ SVerticalBox::Slot()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.35f)[Studio::Surface(FStyleColors::Panel, Source, 7.f, true)]
				+ SHorizontalBox::Slot().Padding(8, 0, 0, 0)[Studio::Surface(FStyleColors::Panel, Destinations, 7.f, true)]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 4)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[Command(TEXT("Batch.Copy"), TEXT("复制片段"), [this] { Copy(); })]
				+ SHorizontalBox::Slot().VAlign(VAlign_Center).Padding(10, 0)[SAssignNew(ClipboardLabel, STextBlock).Font(Studio::Font(9))]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 3)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Studio::Label(TEXT("起点 / 偏移 (ms)"))]
				+ SHorizontalBox::Slot().Padding(8, 0)[SAssignNew(TimeInput, SEditableTextBox).Tag(TEXT("Batch.Time")).Text(INVTEXT("0")).OnTextChanged_Lambda(Changed)]
				+ SHorizontalBox::Slot().AutoWidth()[ReviewButton(TEXT("Batch.Paste"), TEXT("预检粘贴"), Batch::EOperation::Paste)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(5, 0)[ReviewButton(TEXT("Batch.Shift"), TEXT("预检平移"), Batch::EOperation::Shift)]
				+ SHorizontalBox::Slot().AutoWidth()[ReviewButton(TEXT("Batch.Delete"), TEXT("预检删除"), Batch::EOperation::Delete)]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 9)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Studio::Label(TEXT("源动作改名"))]
				+ SHorizontalBox::Slot().Padding(8, 0)[SAssignNew(NameInput, SEditableTextBox).Tag(TEXT("Batch.Name")).HintText(INVTEXT("新标识符")).OnTextChanged_Lambda(Changed)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)[ReviewButton(TEXT("Batch.Action"), TEXT("预检动作改名"), Batch::EOperation::RenameAction)]
				+ SHorizontalBox::Slot().AutoWidth()[ReviewButton(TEXT("Batch.Slot"), TEXT("预检槽位改名"), Batch::EOperation::RenameSlot)]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				Studio::Surface(FStyleColors::Header, SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().Padding(0, 0, 10, 0).VAlign(VAlign_Center)
				[SAssignNew(Status, STextBlock).Tag(TEXT("Batch.Status")).AutoWrapText(true).Font(Studio::Font(9))]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[SAssignNew(ApplyButton, SButton).Tag(TEXT("Batch.Apply")).ContentPadding(FMargin(13, 7)).IsEnabled(false)
					.OnClicked_Lambda([this] { Apply(); return FReply::Handled(); })[Studio::Label(TEXT("应用整批"), FStyleColors::AccentBlue, 10, true)]],
					FMargin(10, 8), true)
			], FMargin(12, 9))
		];
	}

	void SDskBatch::Notify(const FString& Text, bool bError)
	{
		Status->SetText(FText::FromString(Text));
		Status->SetColorAndOpacity(bError ? FStyleColors::Warning : FStyleColors::Foreground);
	}

	void SDskBatch::InvalidatePlan()
	{
		Plan = {};
		if (ApplyButton) { ApplyButton->SetEnabled(false); }
		if (Status) { Notify(TEXT("从技能列表选择源动作，点击片段和目标行切换选择。预检后再应用。")); }
	}

	bool SDskBatch::Current()
	{
		if (!Document || Document->SessionId() != Session || Document->Set().Fingerprint != Version
			|| !Document->Valid() || !Document->FindAction(Selection.State))
		{
			InvalidatePlan();
			Notify(TEXT("草稿已变更或没有有效动作，请重新选择。"), true);
			return false;
		}
		return true;
	}

	void SDskBatch::Refresh(TSharedRef<FWorkspace> InDocument, FName InState)
	{
		const bool bNew = Document.Get() != &InDocument.Get() || Session != InDocument->SessionId();
		if (!bNew && Version == InDocument->Set().Fingerprint && Selection.State == InState) { return; }
		Document = InDocument;
		Session = Document->SessionId();
		Version = Document->Set().Fingerprint;
		if (bNew) { Clipboard = {}; }
		Selection = {};
		Selection.State = InState;
		NameInput->SetText(FText::GetEmpty());
		TimeInput->SetText(INVTEXT("0"));
		InvalidatePlan();
		Rebuild();
	}

	void SDskBatch::UpdateCount()
	{
		Summary->SetText(FText::FromString(FString::Printf(TEXT("%s    ·    已选 %d 个片段    /    %d 个目标"),
			*Selection.State.ToString(), Selection.Clips.Num(), Selection.Targets.Num())));
		ClipboardLabel->SetText(Clipboard.Clips.Num() ? FText::FromString(FString::Printf(TEXT("剪贴板    %s    ·    %d 个片段"),
			*Clipboard.Source.ToString(), Clipboard.Clips.Num())) : INVTEXT("剪贴板为空  ·  切换动作保留副本，重新打开文档清空"));
	}

	void SDskBatch::Rebuild()
	{
		Clips->ClearChildren();
		Targets->ClearChildren();
		UpdateCount();
		if (!Current()) { return; }
		auto Row = [this](FName ButtonId, FString Title, TFunction<bool()> IsMarked, TFunction<void()> Toggle)
		{
			auto Button = Studio::Click(SNew(STextBlock).Font(Studio::Font())
				.ColorAndOpacity_Lambda([IsMarked] { return IsMarked() ? FStyleColors::AccentBlue : FStyleColors::Foreground; })
				.Text_Lambda([IsMarked, Title] { return FText::FromString((IsMarked() ? TEXT("[✓]   ") : TEXT("[  ]   ")) + Title); })
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis),
				[this, Toggle] { Toggle(); UpdateCount(); InvalidatePlan(); }, Title, FMargin(6, 6));
			Button->SetTag(ButtonId);
			return Button;
		};
		int32 Index = 0;
		for (const auto& Clip : Document->FindAction(Selection.State)->Clips)
		{
			const FGuid Id = Clip.StableId;
			const FString Range = FString::FromInt(Clip.StartMs) + (Clip.EndMs < 0 ? FString() : TEXT(" – ") + FString::FromInt(Clip.EndMs));
			const FString Title = Range + TEXT(" ms    ·    ") + Clip.Track.ToString() + TEXT("    ") + Clip.Arguments;
			Clips->AddSlot()[Row(FName(*FString::Printf(TEXT("Batch.Clip.%d"), Index++)), Title,
				[this, Id] { return Selection.Clips.Contains(Id); },
				[this, Id] { if (!Selection.Clips.Remove(Id)) { Selection.Clips.Add(Id); } })];
		}
		if (!Index) { Clips->AddSlot().Padding(6)[Studio::Label(TEXT("当前动作没有片段，可作为粘贴目标。"))]; }
		for (FName State : Document->States())
		{
			const auto* Action = Document->FindAction(State);
			if (!Action || Action->bInstant) { continue; }
			const FString Title = State.ToString() + FString::Printf(TEXT("    ·    %d ms"), Action->DurationMs);
			const FString TargetId = TEXT("Batch.Target.") + State.ToString();
			Targets->AddSlot()[Row(TargetId.Len() < NAME_SIZE ? FName(*TargetId) : NAME_None, Title,
				[this, State] { return Selection.Targets.Contains(State); },
				[this, State] { if (!Selection.Targets.Remove(State)) { Selection.Targets.Add(State); } })];
		}
	}

	void SDskBatch::Copy()
	{
		if (!Current()) { return; }
		InvalidatePlan();
		FString Error;
		if (!Clipboard.Copy(*Document, Selection, Error)) { Notify(Error, true); return; }
		UpdateCount();
		Notify(Clipboard.CrossSkillLimit.IsEmpty() ? FString(TEXT("已复制。勾选一个或多个目标，填写粘贴起点后预检。")) : Clipboard.CrossSkillLimit);
	}

	void SDskBatch::Review(Batch::EOperation Op)
	{
		if (!Current()) { return; }
		InvalidatePlan();
		if (!CanEdit.Get()) { Notify(TEXT("请先应用或放弃其他面板中待处理的编辑。"), true); return; }
		Selection.Name = NameInput->GetText().ToString().TrimStartAndEnd();
		if (Op == Batch::EOperation::Paste || Op == Batch::EOperation::Shift)
		{
			const FString Text = TimeInput->GetText().ToString().TrimStartAndEnd();
			const FString Digits = Text.Mid(Text.StartsWith(TEXT("-")) || Text.StartsWith(TEXT("+")) ? 1 : 0);
			bool bValid = !Digits.IsEmpty() && Digits.Len() <= 10;
			for (TCHAR Ch : Digits) { bValid &= Ch >= '0' && Ch <= '9'; }
			const int64 Value = bValid ? FCString::Atoi64(*Text) : 0;
			if (!bValid || Value < MIN_int32 || Value > MAX_int32)
			{
				Notify(TEXT("请输入整数毫秒，平移可为负数。"), true);
				return;
			}
			Selection.Milliseconds = int32(Value);
		}
		FString Report;
		const bool bReady = Plan.Prepare(*Document, Op, Selection, Clipboard, Report);
		ApplyButton->SetEnabled(bReady);
		Notify(Report, !bReady);
	}

	void SDskBatch::Apply()
	{
		if (!Current()) { return; }
		if (!CanEdit.Get()) { Notify(TEXT("请先处理其他面板中的编辑。"), true); return; }
		FString Report;
		if (!Plan.Apply(*Document, Report)) { Notify(Report, true); return; }
		const FName State = Plan.ResultState();
		Refresh(Document.ToSharedRef(), State);
		OnChanged.ExecuteIfBound(State);
		Notify(Report);
	}
}
