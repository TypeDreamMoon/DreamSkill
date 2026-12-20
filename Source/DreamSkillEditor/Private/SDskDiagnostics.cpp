// Copyright DreamMoon. All Rights Reserved.

#include "SDskDiagnostics.h"
#include "SDskWorkspace.h"
#include "SDskPreview.h"
#include "SDskRegisteredTracks.h"
#include "DreamSkillTrackRegistry.h"
#include "DskSlate.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"

namespace UE::DreamSkill::Editor
{
	namespace Audit
	{
		static const TCHAR* GroupName(EGroup Group)
		{
			switch (Group)
			{
			case EGroup::Source: return TEXT("源码");
			case EGroup::File: return TEXT("文件引用");
			case EGroup::Backend: return TEXT("执行后端");
			case EGroup::Stage: return TEXT("演出");
			case EGroup::Track: return TEXT("注册轨道");
			case EGroup::Preview: return TEXT("预览资产");
			case EGroup::Project: return TEXT("项目绑定");
			default: return TEXT("全部");
			}
		}

		static TSharedRef<SWidget> Badge(ELevel Level)
		{
			switch (Level)
			{
			case ELevel::Error: return Studio::Label(TEXT("错误"), FStyleColors::AccentRed, 9, true);
			case ELevel::Warning: return Studio::Label(TEXT("注意"), FStyleColors::AccentOrange, 9, true);
			case ELevel::Binding: return Studio::Label(TEXT("待核对"), FStyleColors::AccentBlue, 9, true);
			default: return Studio::Label(TEXT("通过"), FStyleColors::AccentGreen, 9, true);
			}
		}
	}

	void SDskDiagnostics::Construct(const FArguments&, TSharedRef<SDskWorkspace> InOwner)
	{
		Owner = InOwner;
		ChildSlot
		[
			Studio::Surface(FStyleColors::Panel, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 18, 0)
				[Studio::Label(TEXT("诊断中心"), FStyleColors::ForegroundHeader, 11, true)]
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground)
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text_Lambda([this] { return FText::FromString(Summary); })
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					Studio::Tool(TEXT("Icons.Refresh"), TEXT("重新校验"), [this]
					{
						if (auto Host = Owner.Pin()) { Host->CheckSet(); Refresh(); }
					}, TEXT("重新编译当前草稿，复查文件和资源，不保存。"))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 6)
			[SAssignNew(Filters, SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(3, 3))]
			+ SVerticalBox::Slot().FillHeight(1)[SAssignNew(List, SScrollBox)], FMargin(9, 6))
		];
	}

	void SDskDiagnostics::Refresh()
	{
		// Coalesce keystrokes. Hidden tabs do not read dependencies or build preview plans.
		bPending = true;
	}

	void SDskDiagnostics::Tick(const FGeometry& Geometry, double Now, float Delta)
	{
		SCompoundWidget::Tick(Geometry, Now, Delta);
		if (bPending || Revision != FDreamSkillTrackRegistry::Revision()) { Scan(); }
	}

	void SDskDiagnostics::Scan()
	{
		const auto Host = Owner.Pin();
		if (!Host) { return; }
		bPending = false;
		Revision = FDreamSkillTrackRegistry::Revision();
		const auto& Doc = *Host->Document;
		if (Session != Doc.SessionId())
		{
			Current = Audit::EGroup::All;
			Session = Doc.SessionId();
			List->ScrollToStart();
		}
		Audit::FBindings Bindings;
		Bindings.References = Host->TemplateReferences;
		for (const auto& Pair : Host->Preview->Resources) { Bindings.Live.Add(Pair.Key, TWeakObjectPtr<UObject>(Pair.Value.Get())); }
		Bindings.Compatible = [&Host](UObject* Asset, FString& Error) { return Host->Preview->CanBind(Asset, Error); };
		Rows = Audit::Inspect(Doc, Bindings);
		int32 Errors = 0, Warnings = 0, Checks = 0;
		for (const auto& Row : Rows)
		{
			Errors += Row.Level == Audit::ELevel::Error;
			Warnings += Row.Level == Audit::ELevel::Warning;
			Checks += Row.Level == Audit::ELevel::Binding;
		}
		Summary = FString::Printf(TEXT("%d 错误    ·    %d 注意    ·    %d 待核对%s"), Errors, Warnings, Checks,
			Doc.Valid() ? TEXT("") : TEXT("    ·    修复编译错误后复查依赖"));
		Rebuild();
	}

	void SDskDiagnostics::Filter(Audit::EGroup Group)
	{
		Current = Group;
		List->ScrollToStart();
		Rebuild();
	}

	void SDskDiagnostics::Rebuild()
	{
		using namespace Audit;
		Filters->ClearChildren();
		List->ClearChildren();
		for (auto Group : { EGroup::All, EGroup::Source, EGroup::File, EGroup::Backend, EGroup::Stage, EGroup::Track, EGroup::Preview, EGroup::Project })
		{
			int32 Count = 0;
			for (const auto& Row : Rows) { Count += Group == EGroup::All || Group == Row.Group; }
			const bool Selected = Current == Group;
			auto Button = Studio::Click(Studio::Label(FString::Printf(TEXT("%s  %d"), GroupName(Group), Count),
				Selected ? FStyleColors::ForegroundHeader : FStyleColors::Foreground, 9, Selected),
				[this, Group] { Filter(Group); }, GroupName(Group), FMargin(8, 4));
			Button->SetTag(FName(*FString::Printf(TEXT("Diagnostics.Filter.%d"), int32(Group))));
			Filters->AddSlot()[Studio::Surface(Selected ? FStyleColors::SelectInactive : FStyleColors::Header, Button, 0.f, true)];
		}
		int32 Count = 0;
		for (const auto& Row : Rows)
		{
			if (Current != EGroup::All && Current != Row.Group) { continue; }
			auto Actions = SNew(SHorizontalBox);
			if (Row.Session.IsValid())
			{
				auto RepairButton = Studio::Tool(NAME_None, TEXT("修复声明"), [this, Row] { Fix(Row); }, Row.Advice, FStyleColors::AccentBlue);
				RepairButton->SetTag(TEXT("Diagnostics.Repair"));
				Actions->AddSlot().AutoWidth()[RepairButton];
			}
			if (!Row.State.IsNone())
			{
				Actions->AddSlot().AutoWidth()[Studio::Tool(NAME_None, TEXT("资源"), [this, Row] { Locate(Row, true); }, Row.State.ToString())];
			}
			if (!Row.Site.File.IsEmpty())
			{
				const auto Path = FString::Printf(TEXT("%s    %d:%d"), *Row.Site.File, Row.Site.Line, Row.Site.Column);
				auto Link = Studio::Click(Studio::Label(Path, FStyleColors::AccentBlue, 9),
					[this, Row] { Locate(Row, false); }, TEXT("定位源码    ") + Path, FMargin(6, 5));
				Link->SetTag(TEXT("Diagnostics.Source"));
				Actions->AddSlot().AutoWidth().MaxWidth(215.f)[Link];
			}
			List->AddSlot().Padding(0, 0, 0, 2)
			[
				Studio::Surface(Count++ % 2 ? FStyleColors::Panel : FStyleColors::Header, SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[SNew(SBox).WidthOverride(56.f)[Badge(Row.Level)]]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[SNew(SBox).WidthOverride(74.f)[Studio::Label(GroupName(Row.Group), FStyleColors::Foreground, 9)]]
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[SNew(STextBlock).Font(Studio::Font(10, true)).AutoWrapText(true).Text(FText::FromString(Row.Title))]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 0)
					[SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground).AutoWrapText(true).Text(FText::FromString(Row.Advice))]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Actions], FMargin(10, 6))
			];
		}
		if (!Count)
		{
			List->AddSlot().Padding(12, 8)[Studio::Label(TEXT("此分类没有检查项，可选择「全部」查看其他结果。"), FStyleColors::Foreground)];
		}
	}

	void SDskDiagnostics::Locate(const Audit::FRow& Row, bool AsResource)
	{
		auto Host = Owner.Pin();
		if (!Host || bPending || Host->Document->SessionId() != Session) { return; }
		if (AsResource)
		{
			if (Host->RigPending() || Host->Registered->Pending() || Host->PendingProperties())
			{
				Host->Status = TEXT("请先应用或重载待编辑的属性。");
				return;
			}
			Host->Select(Row.State, Row.TimeMs);
			Host->FocusPane(SDskWorkspace::EPane::Bindings);
		}
		else { Host->Reveal(Row.Site.File, Row.Site.Line, Row.Site.Column); }
	}

	void SDskDiagnostics::Fix(Audit::FRow Row)
	{
		auto Host = Owner.Pin();
		if (!Host) { return; }
		if (Host->RigPending() || Host->Registered->Pending() || Host->PendingProperties())
		{
			Host->Status = TEXT("请先应用或重载待编辑的属性。");
			return;
		}
		FString Error;
		if (!Audit::Repair(*Host->Document, Row, Error)) { Host->Status = Error; Refresh(); return; }
		Host->Refresh();
		Host->Status = TEXT("已在草稿中修复声明名。Ctrl+Z 撤销。");
	}
}
