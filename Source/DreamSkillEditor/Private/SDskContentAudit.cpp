// Copyright DreamMoon. All Rights Reserved.

#include "SDskContentAudit.h"
#include "SDskWorkspace.h"
#include "SDskLoadoutPanel.h"
#include "DskSlate.h"
#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#include "IDesktopPlatform.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SWrapBox.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskContentAudit::ModeButton(EMode Value, const TCHAR* Title)
	{
		return Studio::Click(SNew(STextBlock).Text(FText::FromString(Title)).Font(Studio::Font(10, true))
			.ColorAndOpacity_Lambda([this, Value] { return Mode == Value ? FStyleColors::AccentBlue : FStyleColors::Foreground; }),
			[this, Value] { Switch(Value); }, {}, FMargin(9, 6));
	}

	void SDskContentAudit::Construct(const FArguments&, TSharedRef<SDskWorkspace> InOwner)
	{
		Owner = InOwner;
		Summary = TEXT("选择技能源码目录，或检查当前技能集所在目录。检查会包含已修改的源码草稿。");
		ChildSlot
		[
			Studio::Surface(FStyleColors::Panel, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SWrapBox).UseAllottedSize(true)
				+ SWrapBox::Slot()[Studio::Tool("Icons.Check", TEXT("检查当前目录"), [this] { InspectCurrent(false); },
					TEXT("编译当前目录及子目录中的所有技能集，不保存文件。"), FStyleColors::AccentBlue)]
				+ SWrapBox::Slot()[Studio::Tool("Icons.FolderOpen", TEXT("选目录"), [this] { Choose(); })]
				+ SWrapBox::Slot()[Studio::Tool("Icons.Refresh", TEXT("重新检查"), [this]
					{ if (Directory.IsEmpty()) { InspectCurrent(false); } else { Check(Directory); } })]
				+ SWrapBox::Slot()[Studio::Tool("Icons.Search", TEXT("光标处引用"), [this] { InspectCurrent(true); })]
				+ SWrapBox::Slot()[Studio::Tool("Icons.Save", TEXT("导出报告"), [this] { Export(); },
					TEXT("导出最近一次检查的 JSON 快照，包含未保存文件列表。"))]
				+ SWrapBox::Slot().VAlign(VAlign_Center).Padding(8, 0)
				[
					SNew(SCheckBox).IsChecked_Lambda([this] { return bCheckAssets ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState Value)
					{
						bCheckAssets = Value == ECheckBoxState::Checked;
						Status = TEXT("重新检查后将使用新的资产范围。");
					}).ToolTipText(INVTEXT("在本项目资产注册表中核对预览配置的软引用。检查外部项目时可关闭。"))
					[Studio::Label(TEXT("校验本项目预览资产"))]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(5, 5)
			[
				SNew(STextBlock).AutoWrapText(true).Font(Studio::Font(10))
				.Text_Lambda([this] { return FText::FromString(Summary); })
				.ToolTipText_Lambda([this] { return FText::FromString(Directory); })
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[ModeButton(EMode::Sets, TEXT("技能集"))]
				+ SHorizontalBox::Slot().AutoWidth()[ModeButton(EMode::Issues, TEXT("问题"))]
				+ SHorizontalBox::Slot().AutoWidth()[ModeButton(EMode::References, TEXT("引用"))]
				+ SHorizontalBox::Slot().AutoWidth()[ModeButton(EMode::Impact, TEXT("受影响"))]
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(6, 0)
				[
					SAssignNew(Search, SSearchBox).HintText(INVTEXT("符号、文件、问题或角色"))
					.OnTextChanged_Lambda([this](const FText& Value)
					{
						Filter = Value.ToString().TrimStartAndEnd();
						Location = {};
						Rebuild();
					})
				]
			]
			+ SVerticalBox::Slot().FillHeight(1).Padding(0, 5)
			[
				SAssignNew(List, SListView<FRow>).ListItemsSource(&Rows)
					.OnGenerateRow(this, &SDskContentAudit::Row)
					.OnSelectionChanged_Lambda([this](FRow Item, ESelectInfo::Type)
					{
						if (Item) { ShowExcerpt(Item->Source); }
						else if (Excerpt) { Excerpt->SetVisibility(EVisibility::Collapsed); }
					})
					.OnMouseButtonDoubleClick(this, &SDskContentAudit::OpenRow)
					.SelectionMode(ESelectionMode::Single)
			]
			+ SVerticalBox::Slot().AutoHeight().MaxHeight(96).Padding(0, 0, 0, 3)
			[
				SAssignNew(Excerpt, SMultiLineEditableTextBox)
				.Visibility(EVisibility::Collapsed).IsReadOnly(true)
				.Font(FCoreStyle::GetDefaultFontStyle("Mono", 9)).AutoWrapText(false)
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).Font(Studio::Font(9)).AutoWrapText(true)
				.Text_Lambda([this] { return FText::FromString(FString::Printf(TEXT("%d 条   ·   %s"), Rows.Num(), *Status)); })
			], FMargin(8))
		];
	}

	void SDskContentAudit::Choose()
	{
		if (bRunning) { return; }
		auto* Desktop = FDesktopPlatformModule::Get();
		FString Path;
		if (Desktop && Desktop->OpenDirectoryDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared()),
			TEXT("选择技能源码目录"), Directory.IsEmpty() ? FPaths::ProjectDir() / TEXT("DreamSource/Skill") : Directory, Path))
		{
			Check(Path);
		}
	}

	void SDskContentAudit::Check(const FString& Path)
	{
		const auto Panel = Owner.Pin();
		if (!Panel || bRunning || Path.IsEmpty()) { return; }
		TGuardValue<bool> Running(bRunning, true);
		Directory = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeDirectoryName(Directory);
		const auto& Doc = Panel->Document;
		TMap<FString, FString> Drafts;
		for (const auto& File : Doc->Files())
		{
			const auto Full = Doc->Root() / File;
			if (Doc->Dirty(File) && FPaths::IsUnderDirectory(Full, Directory)) { Drafts.Add(Full, Doc->Draft(File)); }
		}
		Excerpt->SetVisibility(EVisibility::Collapsed);
		ImpactFile.Reset();
		Snapshot.Scan(Directory, Drafts);
		FScopedSlowTask Task(float(Snapshot.Files.Num() + 1), INVTEXT("检查技能引用与装配"));
		Task.MakeDialogDelayed(0.6f, true);
		Audit.Run(Snapshot, bCheckAssets, [&Task](const FString& File)
		{
			Task.EnterProgressFrame(1.f, FText::FromString(File));
			return !Task.ShouldCancel();
		});
		Summary = FString::Printf(TEXT("%s    ·    %d 套    %d 份清单    %d 例通过    %d 错误    %d 警告    %d 份草稿    ·    %s"),
			*FPaths::GetCleanFilename(Directory), Audit.Entries.Num(), Audit.Manifests.Num(), Audit.PassedCases, Audit.Errors(),
			Audit.Problems.Num() - Audit.Errors(), Snapshot.Drafts.Num(),
			Audit.bCancelled ? TEXT("已取消") : Audit.bAssetsChecked ? TEXT("含本地资产") : TEXT("仅源码"));
		Switch(Audit.Problems.IsEmpty() ? EMode::Sets : EMode::Issues);
		Status = Panel->ProductionPending() ? TEXT("检查使用磁盘上的清单和技能，未生成的变体与套装表单不参与。")
			: TEXT("双击定位。修改后请重新检查。");
	}

	void SDskContentAudit::InspectCurrent(bool bAtCaret)
	{
		const auto Panel = Owner.Pin();
		if (!Panel || bRunning) { return; }
		const auto& Doc = *Panel->Document;
		if (Doc.Root().IsEmpty()) { Choose(); return; }
		const auto Cursor = Panel->Source->GetCursorLocation();
		const FString File = Doc.Root() / Doc.Current();
		Check(bAtCaret && !Directory.IsEmpty() && FPaths::IsUnderDirectory(File, Directory) ? Directory : Doc.Root());
		if (bAtCaret && !Audit.bCancelled)
		{
			Switch(EMode::References);
			Location = { Snapshot.Relative(File), Cursor.GetLineIndex() + 1, Cursor.GetOffset() + 1, 1 };
			Status = FString::Printf(TEXT("%s   ·   第 %d 行，第 %d 列    ·   输入关键字可搜索全部引用"), *Location.File, Location.Line, Location.Column);
			Rebuild();
		}
	}

	void SDskContentAudit::Switch(EMode NewMode)
	{
		Mode = NewMode;
		Location = {};
		if (Mode == EMode::Impact && ImpactFile.IsEmpty())
		{
			if (const auto Panel = Owner.Pin()) { ImpactFile = Snapshot.Relative(Panel->Document->Root() / Panel->Document->Current()); }
		}
		Search->SetText(FText::GetEmpty());
		Filter.Reset();
		Status = Mode == EMode::Impact ? TEXT("变更文件    ·    ") + ImpactFile : TEXT("双击定位。修改后请重新检查。");
		Rebuild();
	}

	void SDskContentAudit::Impact(const FString& Path)
	{
		ImpactFile = Path;
		Switch(EMode::Impact);
	}

	void SDskContentAudit::Export()
	{
		if (bRunning || Directory.IsEmpty() || Audit.bCancelled) { Status = TEXT("请先完成检查。"); return; }
		const FString Folder = FPaths::ProjectSavedDir() / TEXT("DreamSkill/Reviews");
		const FString Path = Folder / (FGuid::NewGuid().ToString() + TEXT(".json"));
		if (!IFileManager::Get().MakeDirectory(*Folder, true) || !FFileHelper::SaveStringToFile(
			Audit.Report(Snapshot, TEXT("*"), ImpactFile), *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
			&IFileManager::Get(), FILEWRITE_NoReplaceExisting))
		{
			Status = TEXT("无法写入项目 Saved/DreamSkill/Reviews。");
			return;
		}
		Status = FPaths::ConvertRelativePathToFull(Path);
	}
}
