// Copyright DreamMoon. All Rights Reserved.

#include "SDskContentAudit.h"
#include "SDskWorkspace.h"
#include "SDskLoadoutPanel.h"
#include "DskSlate.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"

namespace UE::DreamSkill::Editor
{
	void SDskContentAudit::Rebuild()
	{
		if (!List) { return; }
		List->ClearSelection();
		Rows.Reset();
		if (Mode == EMode::References)
		{
			for (const auto& R : Audit.Index.Find(Filter, Location.File,
				Location.File.IsEmpty() ? 0 : Location.Line, Location.File.IsEmpty() ? 0 : Location.Column))
			{
				auto Item = MakeShared<FItem>();
				Item->Caption = R.Symbol;
				Item->Entry = R.Set;
				Item->Source = R.bDefinition ? R.Definition : R.Use;
				if (Item->Source.File.IsEmpty()) { Item->Source = R.Use; }
				Item->Definition = R.Definition;
				Item->Description = (R.bDefinition ? TEXT("声明   ·   ") : TEXT("引用   ·   ")) + R.Kind;
				if (!R.Set.IsEmpty()) { Item->Description += TEXT("   /   ") + R.Set; }
				Rows.Add(MoveTemp(Item));
			}
		}
		else if (Mode == EMode::Issues)
		{
			for (const auto& Issue : Audit.Problems)
			{
				if (!Filter.IsEmpty() && !Issue.Code.Contains(Filter) && !Issue.Message.Contains(Filter)
					&& !Issue.File.Contains(Filter) && !Issue.Entry.Contains(Filter)) { continue; }
				auto Item = MakeShared<FItem>();
				Item->Caption = Issue.Code + TEXT("    ") + Issue.Message;
				Item->Description = Issue.Entry;
				Item->Entry = Issue.Entry;
				Item->bError = !Issue.bWarning;
				Item->Source = {Issue.File, Issue.Line, Issue.Column, 1};
				Rows.Add(MoveTemp(Item));
			}
		}
		else
		{
			const bool ImpactMode = Mode == EMode::Impact;
			const auto Affected = ImpactMode ? Audit.AffectedSets(ImpactFile) : TArray<FString>();
			for (const auto& Set : Audit.Entries)
			{
				if (ImpactMode && !Affected.Contains(Set.File)) { continue; }
				if (!Filter.IsEmpty() && !Set.File.Contains(Filter) && !Set.Set.Contains(Filter) && !Set.Character.Contains(Filter)
					&& !Set.Backend.Contains(Filter) && !Set.Sources.ContainsByPredicate([this](const FString& Path)
						{ return Path.Contains(Filter); })) { continue; }
				auto Item = MakeShared<FItem>();
				Item->Caption = Set.bValid ? Set.Set + TEXT("    ·    ") + Set.Character + TEXT("    /    ") + Set.Backend : Set.File;
				Item->Description = Set.bValid
					? FString::Printf(TEXT("%d 槽位    %d 动作    %d 路由    %d 例通过    %d 份来源"), Set.Slots, Set.Actions, Set.Routes, Set.PassedCases, Set.Sources.Num())
					: FString(TEXT("编译失败，查看问题列表"));
				Item->Entry = Set.File;
				Item->Source.File = Set.File;
				Item->bError = !Set.bValid;
				Rows.Add(MoveTemp(Item));
			}
		}
		List->RequestListRefresh();
	}

	TSharedRef<ITableRow> SDskContentAudit::Row(FRow Item, const TSharedRef<STableViewBase>& Parent)
	{
		const auto Color = Item->bError ? FStyleColors::Warning : FStyleColors::ForegroundHeader;
		const auto& Site = Item->Source;
		const auto File = FString::Printf(TEXT("%s    L%d"), *Site.File, Site.Line);
		auto Line = SNew(SHorizontalBox);
		Line->AddSlot().FillWidth(1).VAlign(VAlign_Center)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).Font(Studio::Font(10, true)).ColorAndOpacity(Color)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text(FText::FromString(Item->Caption))
				.ToolTipText(FText::FromString(Item->Caption))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text(FText::FromString(Item->Description))
				.ToolTipText(FText::FromString(Item->Description))
			]
		];
		Line->AddSlot().FillWidth(.8f).VAlign(VAlign_Center).Padding(6, 0)
		[
			Studio::Click(SNew(STextBlock).ColorAndOpacity(FStyleColors::AccentBlue)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text(FText::FromString(File)),
				[this, Item] { OpenRow(Item); }, File, FMargin(3, 4))
		];
		if (!Item->Definition.File.IsEmpty())
		{
			Line->AddSlot().AutoWidth().VAlign(VAlign_Center)
			[Studio::Tool("Icons.ArrowRight", TEXT("定义"), [this, Item] { Navigate(Item->Definition, Item->Entry); },
				Item->Definition.File + TEXT("  L") + FString::FromInt(Item->Definition.Line))];
		}
		Line->AddSlot().AutoWidth().VAlign(VAlign_Center)
		[Studio::Tool(NAME_None, TEXT("影响"), [this, Site] { Impact(Site.File); }, TEXT("显示受此文件影响的入口集"))];
		return SNew(STableRow<FRow>, Parent).Padding(FMargin(6, 5))[Line];
	}

	void SDskContentAudit::ShowExcerpt(const Compiler::FReferenceSite& Site)
	{
		const auto* Value = Snapshot.Files.Find(Site.File);
		if (!Value || Site.Line < 1) { Excerpt->SetVisibility(EVisibility::Collapsed); return; }
		FString Text;
		int32 Line = 1;
		int32 Start = 0;
		for (int32 I = 0; I <= Value->Len() && Line <= Site.Line + 1; ++I)
		{
			if (I < Value->Len() && (*Value)[I] != '\r' && (*Value)[I] != '\n') { continue; }
			if (Line >= Site.Line - 1)
			{
				const int32 Offset = Line == Site.Line ? FMath::Clamp(Site.Column - 100, 0, I - Start) : 0;
				Text += FString::Printf(TEXT("%s %4d   %s%s\n"), Line == Site.Line ? TEXT(">") : TEXT(" "), Line,
					Offset ? TEXT("...") : TEXT(""), *Value->Mid(Start + Offset, FMath::Min(I - Start - Offset, 512)));
			}
			if (I + 1 < Value->Len() && (*Value)[I] == '\r' && (*Value)[I + 1] == '\n') { ++I; }
			++Line;
			Start = I + 1;
		}
		Excerpt->SetText(FText::FromString(Text.TrimEnd()));
		Excerpt->SetVisibility(Text.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		Status = FString::Printf(TEXT("%s    ·    第 %d 行，第 %d 列    ·    检查时的源码快照"), *Site.File, Site.Line, Site.Column);
	}

	void SDskContentAudit::OpenRow(FRow Item)
	{
		if (Item) { Navigate(Item->Source, Item->Entry); }
	}

	void SDskContentAudit::Navigate(const Compiler::FReferenceSite& Site, FString Entry)
	{
		const auto Panel = Owner.Pin();
		if (!Panel || bRunning || Site.File.IsEmpty()) { return; }
		using EPane = SDskWorkspace::EPane;
		const auto& Doc = *Panel->Document;
		const FString* Content = Snapshot.Files.Find(Site.File);
		if (!Content) { Status = TEXT("该文件缺失，请修复来源后重新检查。"); return; }
		ShowExcerpt(Site);
		if (Site.File.EndsWith(TEXT(".cases.json"))) { return; }
		const FString Absolute = Snapshot.Root / Site.File;
		const bool bManifest = Site.File.EndsWith(TEXT(".loadouts.json"));
		const bool bProfile = Site.File.EndsWith(TEXT(".preview.json"));
		auto RelativeToCurrent = [&Doc, &Absolute]
		{
			FString Key = Absolute;
			if (!FPaths::IsUnderDirectory(Absolute, Doc.Root()) || !FPaths::MakePathRelativeTo(Key, *(Doc.Root() + TEXT("/")))) { return FString(); }
			return Key;
		};
		auto Locate = [&]() -> bool
		{
			const FString File = RelativeToCurrent();
			if (File.IsEmpty()) { return false; }
			if (bManifest && FPaths::IsSamePath(FPaths::GetPath(Absolute), Doc.Root()))
			{
				if (Panel->LoadoutPanel->OpenManifest(Absolute)) { Panel->FocusPane(EPane::Loadouts); }
				else { Status = TEXT("未能打开清单，检查当前草稿和清单格式。"); }
				return true;
			}
			if (bProfile) { return false; }
			if (!Doc.Files().Contains(File)) { return false; }
			if (Doc.Draft(File) != *Content) { Status = TEXT("源码已变化，请先重新检查。"); return true; }
			Panel->Reveal(File, Site.Line, Site.Column);
			return true;
		};
		if (Locate()) { return; }
		if (Site.File.EndsWith(TEXT(".dsks"))) { Entry = Site.File; }
		const FString Current = Snapshot.Relative(Doc.Root() / Doc.EntryFile());
		if (!Entry.EndsWith(TEXT(".dsks")) || !Snapshot.Files.Contains(Entry))
		{
			const auto Sets = Audit.AffectedSets(Site.File);
			if (bProfile && Sets.Contains(Current)) { Entry = Current; }
			else if (Sets.Num() == 1) { Entry = Sets[0]; }
			else if (Sets.Num() > 1)
			{
				Impact(Site.File);
				Status = TEXT("此文件被多个技能集引用，请先选择要打开的技能集。");
				return;
			}
		}
		if (!Entry.EndsWith(TEXT(".dsks")) || !Snapshot.Files.Contains(Entry))
		{
			Status = TEXT("未找到引用此文件的技能集    ·    ") + Absolute;
			return;
		}
		if (Entry != Current)
		{
			if (!Panel->ConfirmDiscard() || !Panel->Open(Snapshot.Root / Entry)) { return; }
		}
		if (bProfile) { Panel->FocusPane(EPane::Bindings); return; }
		if (!Locate()) { Status = TEXT("此文件不在已载入的依赖中    ·    ") + Absolute; }
	}
}
