// Copyright DreamMoon. All Rights Reserved.

#include "SDskRegisteredTracks.h"
#include "DreamSkillTrackRegistry.h"
#include "DskSlate.h"
#include "SDskWorkspace.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"

namespace UE::DreamSkill::Editor
{
	namespace RegisteredUI
	{
		static FString Title(FName Type, int32 Version)
		{
			return FString::Printf(TEXT("%s  v%d"), *Type.ToString(), Version);
		}

		static FString Hint(const FDreamSkillTrackField& Field)
		{
			using EType = EDreamSkillTrackFieldType;
			FString Type;
			switch (Field.Type)
			{
			case EType::Number: Type = TEXT("数值"); break;
			case EType::Integer: Type = TEXT("整数"); break;
			case EType::Bool: Type = TEXT("true / false"); break;
			case EType::Name: Type = TEXT("标识符"); break;
			case EType::Text: Type = TEXT("\"文本\""); break;
			case EType::Centimeters: Type = TEXT("cm"); break;
			case EType::Seconds: Type = TEXT("s"); break;
			}
			if (Field.bRanged) { Type += FString::Printf(TEXT("  %g – %g"), Field.Min, Field.Max); }
			return Type;
		}
	}

	void SDskRegisteredTracks::Construct(const FArguments&, TSharedRef<SDskWorkspace> InOwner)
	{
		Owner = InOwner;
		SAssignNew(Lanes, SDskRegisteredLanes);
		auto ApplyButton = Studio::Click(SNew(STextBlock).Font(Studio::Font(10, true)).ColorAndOpacity(FStyleColors::AccentBlue)
			.Text_Lambda([this] { return bCreating ? INVTEXT("创建轨道") : INVTEXT("应用属性"); }),
			[this] { Apply(); }, TEXT("校验并写入当前草稿。Ctrl+Z 撤销。"), FMargin(10, 4));
		ApplyButton->SetTag(TEXT("Track.Apply"));
		ApplyButton->SetEnabled(TAttribute<bool>::CreateLambda([this] { return bReady && (bCreating || Pending()); }));
		auto SourceButton = Studio::Tool("Icons.Link", TEXT("源码"), [this] { Reveal(); });
		SourceButton->SetTag(TEXT("Track.Source"));
		auto Toolbar = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[Studio::Label(TEXT("注册轨道"), FStyleColors::AccentBlue, 10, true)]
			+ SHorizontalBox::Slot().AutoWidth().Padding(12, 0)
			[Studio::Tool("Animation.Forward", TEXT("播放 / 暂停"), [Weak = Owner] { if (auto W = Weak.Pin()) { W->TogglePlay(); } })]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Font(Studio::Font(10, true)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text_Lambda([this] { return FText::FromString(FString::Printf(TEXT("%s    ·    %d ms"), *Current.ToString(), Lanes->Time)); })
			]
			+ SHorizontalBox::Slot().AutoWidth()[SourceButton]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Refresh", TEXT("重载"), [this] { LoadSelection(); }, TEXT("放弃未应用的轨道输入并重新读取属性"))]
			+ SHorizontalBox::Slot().AutoWidth()[ApplyButton];
		auto Pane = [](FString Header, TSharedRef<SWidget> Content)
		{
			return Studio::Surface(FStyleColors::Panel, SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(9, 6)[Studio::Label(Header, FStyleColors::Foreground, 9, true)]
				+ SVerticalBox::Slot().FillHeight(1).Padding(5, 0, 4, 5)[Content]);
		};
		Lanes->OnPick = [Weak = SharedThis(this).ToWeakPtr()](FName Id, int32 Ms)
		{
			if (const auto Panel = Weak.Pin()) { Panel->Select(Id, Ms); }
		};
		ChildSlot
		[
			Studio::Surface(FStyleColors::Background, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Studio::Surface(FStyleColors::Header, Toolbar, FMargin(10, 3))]
			+ SVerticalBox::Slot().FillHeight(1).Padding(0, 2)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(.21f)
				[Pane(TEXT("类型与版本   /   点击新建"), SAssignNew(Types, SScrollBox))]
				+ SHorizontalBox::Slot().FillWidth(.46f).Padding(2, 0)
				[SNew(SScrollBox) + SScrollBox::Slot()[Lanes.ToSharedRef()]]
				+ SHorizontalBox::Slot().FillWidth(.33f)
				[Pane(TEXT("轨道属性   /   * 必填"), SAssignNew(Fields, SScrollBox))]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(10, 5)
			[
				SNew(STextBlock).Font(Studio::Font(9)).AutoWrapText(true)
				.ColorAndOpacity_Lambda([this] { return Message.IsEmpty() ? FStyleColors::Foreground : FStyleColors::Warning; })
				.Text_Lambda([this] { return FText::FromString(Message.IsEmpty() ? TEXT("离线预览    ·    ") + Sample : Message); })
			])
		];
		Catalog();
	}

	void SDskRegisteredTracks::Catalog()
	{
		CatalogRevision = FDreamSkillTrackRegistry::Revision();
		Types->ClearChildren();
		const auto Entries = FDreamSkillTrackRegistry::List();
		if (Entries.IsEmpty()) { Types->AddSlot()[Studio::Label(TEXT("尚未注册类型"), FStyleColors::Foreground)]; }
		for (const auto& Item : Entries)
		{
			const auto Title = RegisteredUI::Title(Item.Type, Item.Version);
			const auto Origin = Item.bBlueprint ? TEXT("蓝图") : TEXT("C++");
			const FString Detail = FString::Printf(TEXT("%s    ·    %s"), Origin,
				Item.Label.IsEmpty() ? (Item.bPreview ? TEXT("可预览") : TEXT("无预览")) : *Item.Label);
			auto Add = Studio::Click(SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[Studio::Label(TEXT("+  ") + Title, FStyleColors::ForegroundHeader, 10, true)]
					+ SVerticalBox::Slot().AutoHeight().Padding(16, 2, 0, 0)[Studio::Label(Detail, FStyleColors::Foreground, 9)],
					[this, Type = Item.Type, Version = Item.Version] { Begin(Type, Version); }, Title + TEXT("    ") + Detail, FMargin(5, 4));
			const FString ButtonTag = FString::Printf(TEXT("Track.Add.%s.%d"), *Item.Type.ToString(), Item.Version);
			if (ButtonTag.Len() < NAME_SIZE) { Add->SetTag(FName(*ButtonTag)); }
			Types->AddSlot().Padding(1, 1)[Add];
		}
	}

	void SDskRegisteredTracks::Tick(const FGeometry&, double, float)
	{
		Poll();
	}

	void SDskRegisteredTracks::Poll()
	{
		if (CatalogRevision == FDreamSkillTrackRegistry::Revision()) { return; }
		Catalog();
		if (!Pending()) { LoadSelection(); }
		else { Message = TEXT("注册目录已变动。请核对输入并重载属性。"); }
		Seek(Lanes->Time);
	}

	const FDreamSkillTrack* SDskRegisteredTracks::SelectedTrack() const
	{
		return Lanes->Rows.FindByPredicate([this](const auto& Track) { return Track.Id == Lanes->Selected; });
	}

	void SDskRegisteredTracks::Configure(FName State)
	{
		const auto W = Owner.Pin();
		const auto* Action = W ? W->Document->FindAction(State) : nullptr;
		if (State != Current) { Lanes->Selected = NAME_None; }
		Current = State;
		Lanes->Duration = Action ? Action->DurationMs : 0;
		Lanes->Rows.Reset();
		if (Action) { Lanes->Rows = Action->Tracks; }
		if (!SelectedTrack()) { Lanes->Selected = Lanes->Rows.IsEmpty() ? NAME_None : Lanes->Rows[0].Id; }
		Lanes->Invalidate(EInvalidateWidgetReason::Layout);
		if (CatalogRevision != FDreamSkillTrackRegistry::Revision()) { Catalog(); }
		if (!Pending()) { LoadSelection(); }
		else { Message = TEXT("保留了 ") + SheetState.ToString() + TEXT(" 的输入。请返回原动作应用，或重载属性。"); }
	}

	void SDskRegisteredTracks::Seek(int32 Ms)
	{
		Lanes->Time = Ms;
		Lanes->Invalidate(EInvalidateWidgetReason::Paint);
		const auto* Track = SelectedTrack();
		if (!Track) { Sample = TEXT("选择左侧类型，或点击时间条上的轨道。"); return; }
		const FString Prefix = FString::Printf(TEXT("%s    [%d, %d) ms    ·    "), *Track->Id.ToString(), Track->StartMs, Track->EndMs);
		if (Ms < Track->StartMs || Ms >= Track->EndMs) { Sample = Prefix + TEXT("当前时刻未激活"); return; }
		FString Output;
		const bool bPreview = FDreamSkillTrackRegistry::Preview(*Track, Ms, Output);
		Sample = Prefix + (bPreview ? Output : TEXT("此版本未提供预览或注册已失效"));
	}

	void SDskRegisteredTracks::Select(FName Id, int32 Ms)
	{
		const auto W = Owner.Pin();
		if (!W) { return; }
		if (!Id.IsNone() && (Id != Lanes->Selected || bCreating))
		{
			if (Pending()) { Message = TEXT("请先应用或重载当前轨道属性。"); return; }
			Lanes->Selected = Id;
			LoadSelection();
		}
		W->bPlaying = false;
		W->Seek(Ms);
	}

	void SDskRegisteredTracks::ResetSheet()
	{
		Fields->ClearChildren();
		Edits.Reset();
		Message.Reset();
		Sheet = {};
		Schema = {};
		Name.Reset();
		bEditedId = bCreating = bReady = false;
		SheetState = Current;
		SheetRevision = FDreamSkillTrackRegistry::Revision();
	}

	void SDskRegisteredTracks::LoadSelection()
	{
		ResetSheet();
		const auto* Track = SelectedTrack();
		if (!Track) { return; }
		if (!FDreamSkillTrackRegistry::Find(Track->Type, Track->Version, Schema) || !Schema.Matches(*Track))
		{
			Message = TEXT("轨道未注册或参数与当前版本不匹配，请检查注册并重新校验。");
			return;
		}
		Name = Track->Id.ToString();
		BuildForm();
	}

	void SDskRegisteredTracks::Begin(FName Type, int32 Version)
	{
		if (Pending()) { Message = TEXT("请先应用或重载当前轨道属性。"); return; }
		ResetSheet();
		if (!FDreamSkillTrackRegistry::Find(Type, Version, Schema))
		{
			Message = TEXT("注册已失效。");
			return;
		}
		bCreating = true;
		Name = Type.ToString();
		for (int32 I = 2; Lanes->Rows.ContainsByPredicate([this](const auto& Row) { return Row.Id == FName(*Name); }); ++I)
		{
			Name = Type.ToString().Left(NAME_SIZE - 12) + FString::FromInt(I);
		}
		if (const auto W = Owner.Pin()) { W->bPlaying = false; }
		BuildForm();
	}

	void SDskRegisteredTracks::BuildForm()
	{
		const auto W = Owner.Pin();
		if (!W || !Sheet.OpenTrack(*W->Document, Current, bCreating ? NAME_None : Lanes->Selected, Schema, Lanes->Time, Message)) { return; }
		bReady = true;
		const FString Title = RegisteredUI::Title(Schema.Type, Schema.Version);
		Fields->AddSlot().Padding(4, 1, 4, 4)
		[
			Studio::Label((bCreating ? TEXT("新建") : Name) + TEXT("    ·    ") + Title, FStyleColors::AccentBlue, 10, true)
		];
		auto AddField = [&](int32 Index, FString Label, FString Hint, FString Initial, FString Tip, FName InputTag)
		{
			Fields->AddSlot().Padding(4, 2)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(.34f).VAlign(VAlign_Center)
				[Studio::Label(Label, FStyleColors::Foreground, 9)]
				+ SHorizontalBox::Slot().FillWidth(.40f)
				[
					SNew(SEditableTextBox).Tag(InputTag).Text(FText::FromString(Initial)).Font(Studio::Font(9))
					.ToolTipText(FText::FromString(Tip))
					.HintText(FText::FromString(Hint))
					.OnTextChanged_Lambda([this, Index, Initial](const FText& Text)
					{
						const FString Value = Text.ToString();
						const bool bChanged = !Initial.Equals(Value, ESearchCase::CaseSensitive);
						if (Index == INDEX_NONE) { Name = Value; bEditedId = bChanged; }
						else if (bChanged) { Edits.Add(Index, Value); }
						else { Edits.Remove(Index); }
						Message.Reset();
					})
				]
				+ SHorizontalBox::Slot().FillWidth(.26f).VAlign(VAlign_Center).Padding(6, 0, 0, 0)
				[Studio::Label(Hint, FStyleColors::Foreground, 9)]
			];
		};
		if (bCreating) { AddField(INDEX_NONE, TEXT("名称 *"), TEXT("标识符"), Name, TEXT("动作内唯一"), TEXT("Track.Id")); }
		for (const int32 Index : Sheet.Groups()[0].Fields)
		{
			const auto& Field = Sheet.Field(Index);
			const auto* Param = Index >= 2 ? &Schema.Fields[Index - 2] : nullptr;
			const FString Hint = Param ? RegisteredUI::Hint(*Param) : TEXT("ms / @标记");
			FString Label = Param && !Param->Label.IsEmpty() ? Param->Label : Field.Key;
			if (!Param || Param->bRequired) { Label += TEXT(" *"); }
			FString Tip = Field.Key + TEXT("    ") + Hint;
			if (Param && !Param->DefaultValue.IsEmpty()) { Tip += TEXT("    默认 ") + Param->DefaultValue; }
			if (Field.bCanRemove) { Tip += TEXT("    清空可移除该字段"); }
			const FString FieldTag = TEXT("Track.Field.") + Field.Key;
			AddField(Index, Label, Hint, Field.Value, Tip, FieldTag.Len() < NAME_SIZE ? FName(*FieldTag) : NAME_None);
		}
		Fields->ScrollToStart();
	}

	void SDskRegisteredTracks::Apply()
	{
		const auto W = Owner.Pin();
		if (!W || !bReady) { return; }
		if (SheetState != Current || SheetRevision != FDreamSkillTrackRegistry::Revision())
		{
			Message = TEXT("动作或注册目录已变化，请返回原动作或重载。");
			return;
		}
		const auto Id = Name.TrimStartAndEnd();
		TSet<int32> Removed;
		for (const auto& Edit : Edits)
		{
			if (Sheet.Field(Edit.Key).bCanRemove && Edit.Value.TrimStartAndEnd().IsEmpty()) { Removed.Add(Edit.Key); }
		}
		if (bCreating ? !Sheet.CreateTrack(*W->Document, Id, Schema, Edits, Message)
			: !Sheet.Apply(*W->Document, Edits, Message, Removed)) { return; }
		ResetSheet();
		Lanes->Selected = FName(*Id);
		W->Refresh();
		if (const auto* Track = SelectedTrack()) { W->Seek(Track->StartMs); }
		W->Status = TEXT("已更新轨道    ·    ") + Id + TEXT("    ·    Ctrl+Z 撤销");
	}

	void SDskRegisteredTracks::Reveal()
	{
		const auto W = Owner.Pin();
		if (!W || !bReady || bCreating || SheetState != Current)
		{
			Message = TEXT("请先选择当前动作中已有的本地轨道。");
			return;
		}
		W->bPlaying = false;
		const auto Site = Sheet.Site(Sheet.Groups()[0].Owner);
		W->Reveal(Sheet.File(), Site.Line, Site.Column);
	}
}
