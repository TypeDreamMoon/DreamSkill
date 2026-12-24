// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskSlate.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Widgets/Layout/SBox.h"

namespace UE::DreamSkill::Editor
{
	void SDskWorkspace::RememberSelection()
	{
		if (!bPersistPanes || Document->Root().IsEmpty()) { return; }
		Recent.Remember({ Document->Root() / Document->EntryFile(), Selected, PositionMs });
		if (auto* Config = GConfig->FindConfigFile(GEditorPerProjectIni)) { Recent.Save(*Config); }
	}

	void SDskWorkspace::OpenBookmark(FSetBookmark Bookmark)
	{
		if (!FPaths::FileExists(Bookmark.Path))
		{
			Status = TEXT("找不到技能集，请重新定位文件    ·    ") + Bookmark.Path;
			return;
		}
		if (!ConfirmDiscard() || !Open(Bookmark.Path) || !Document->Valid()) { return; }
		if (const auto* Action = Document->FindAction(Bookmark.Action))
		{
			Select(Bookmark.Action, FMath::Clamp(Bookmark.TimeMs, 0, Action->DurationMs));
			RememberSelection();
		}
	}

	void SDskWorkspace::RecentMenu(FMenuBuilder& Menu)
	{
		for (const auto& Item : Recent.Entries)
		{
			Menu.AddMenuEntry(FText::FromString(Item.Path), FText::FromName(Item.Action), Icons::Get("Files"),
				FUIAction(FExecuteAction::CreateSP(SharedThis(this), &SDskWorkspace::OpenBookmark, Item)));
		}
		Menu.AddMenuSeparator();
		Menu.AddMenuEntry(INVTEXT("启动时恢复上一次的技能集"), INVTEXT("仅在本项目的交互式编辑器中恢复。不会恢复未保存的修改。"), {},
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this]
			{
				Recent.bResume = !Recent.bResume;
				if (bPersistPanes)
				{
					if (auto* Config = GConfig->FindConfigFile(GEditorPerProjectIni)) { Recent.Save(*Config); }
				}
			}), FCanExecuteAction(), FIsActionChecked::CreateSPLambda(SharedThis(this), [this] { return Recent.bResume; })),
			NAME_None, EUserInterfaceActionType::ToggleButton);
	}

	TSharedRef<SWidget> SDskWorkspace::RecentList()
	{
		if (!Recent.Entries.Num()) { return SNullWidget::NullWidget; }
		const auto Rows = SNew(SVerticalBox);
		Rows->AddSlot().AutoHeight().Padding(2, 25, 0, 6)[Studio::Label(TEXT("最近打开"), FStyleColors::ForegroundHeader, 10, true)];
		for (int32 I = 0; I < FMath::Min(4, Recent.Entries.Num()); ++I)
		{
			const FSetBookmark Item = Recent.Entries[I];
			const FString Title = FPaths::GetCleanFilename(Item.Path) + TEXT("    ·    ") + FPaths::GetCleanFilename(FPaths::GetPath(Item.Path));
			Rows->AddSlot().AutoHeight().Padding(0, 1)[Studio::Click(SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)[Studio::Glyph("Files", FStyleColors::Foreground, 14)]
				+ SHorizontalBox::Slot().FillWidth(1)[Studio::Label(Title, FStyleColors::ForegroundHeader)]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Label(Item.Action.IsNone() ? FString() : Item.Action.ToString(), FStyleColors::AccentBlue)],
				[this, Item] { OpenBookmark(Item); }, Item.Path, FMargin(5, 6))];
		}
		return SNew(SBox).MaxDesiredWidth(480)[Rows];
	}
}
