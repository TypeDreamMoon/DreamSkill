// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskSlate.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SScrollBox.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskWorkspace::Browser(bool bSources)
	{
		auto& Search = bSources ? SourceFilter : Filter;
		auto& List = bSources ? Sources : Files;
		return Studio::Surface(FStyleColors::Panel, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(10, 10)
			[
				SAssignNew(Search, SSearchBox).HintText(bSources ? INVTEXT("搜索文件") : INVTEXT("搜索技能或动作"))
					.OnTextChanged_Lambda([this](const FText&) { BuildLibrary(); })
			]
			+ SVerticalBox::Slot().FillHeight(1).Padding(6, 0)[SAssignNew(List, SScrollBox)]
			+ SVerticalBox::Slot().AutoHeight().Padding(12, 10)
			[
				SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground)
				.Text_Lambda([this] { return FText::FromString(FString::Printf(TEXT("%d 个技能    /    %d 个动作"),
					Document->Set().Slots.Num(), ActionCount)); })
			]);
	}

	void SDskWorkspace::Reveal(FString File, int32 Line, int32 Column)
	{
		Show(File, Line, Column);
		FocusPane(EPane::Files);
		FocusPane(EPane::Source);
		BuildLibrary();
	}

	void SDskWorkspace::Visit(FName State)
	{
		if (Selected != State && RigPending()) { FocusPane(EPane::Rig); Status = TEXT("请先应用或还原摄影机关键帧。"); return; }
		const auto* Shot = Document->FindAction(State);
		FocusPane(Shot && Shot->CameraRig.bEnabled ? EPane::Rig : EPane::Details);
		if (ViewMode == EView::Source) { FocusPane(EPane::Preview); }
		Select(State, 0);
	}

	void SDskWorkspace::BuildLibrary()
	{
		if (!Files || !Filter || !Sources || !SourceFilter) { return; }
		Sources->ClearChildren();
		Files->ClearChildren();
		const FString Query = Filter->GetText().ToString().TrimStartAndEnd();
		int32 Matches = 0;
		const FString FileQuery = SourceFilter->GetText().ToString().TrimStartAndEnd();
		{
			for (const FString& File : Document->Files())
			{
				if (!FileQuery.IsEmpty() && !File.Contains(FileQuery)) { continue; }
				const bool bCurrent = Document->Current() == File;
				auto Color = File.EndsWith(TEXT(".dsk")) ? FStyleColors::AccentBlue : File.EndsWith(TEXT(".dtr")) ? FStyleColors::AccentOrange : FStyleColors::AccentPurple;
				Sources->AddSlot().Padding(0, 1)
				[
					Studio::Surface(bCurrent ? FStyleColors::SelectParent : FStyleColors::Panel,
						Studio::Click(SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 7, 0)[Studio::Glyph(File.EndsWith(TEXT(".dtr")) ? "Graph" : File.EndsWith(TEXT(".dsk")) ? "Skills" : "Source", Color, 14)]
						+ SHorizontalBox::Slot().FillWidth(1)[Studio::Label(File, bCurrent ? FStyleColors::AccentBlue : FStyleColors::ForegroundHeader)]
						+ SHorizontalBox::Slot().AutoWidth()
						[SNew(STextBlock).ColorAndOpacity(FStyleColors::AccentOrange).Text_Lambda([this, File] { return Document->Dirty(File) ? INVTEXT("*") : FText::GetEmpty(); })],
						[this, File] { Reveal(File); }, File, FMargin(7, 6)), 0, true)
				];
			}
		}
		if (Document->Valid())
		{
			const auto& Set = Document->Set();
			TArray<FName> Slots;
			Set.Slots.GetKeys(Slots);
			Slots.Sort(FNameLexicalLess());
			for (FName Key : Slots)
			{
				const auto& Def = Set.Slots[Key];
				const FString Title = Def.DisplayName.IsEmpty() ? Def.SkillId.ToString() : Def.DisplayName.ToString();
				const FString Prefix = Key.ToString() + TEXT(".");
				const bool bMatch = Query.IsEmpty() || Title.Contains(Query) || Key.ToString().Contains(Query) || Def.SkillId.ToString().Contains(Query);
				TArray<const FDreamSkillAction*> Found;
				for (const auto& Action : Def.Actions)
				{
					if (bMatch || (Prefix + Action.Id.ToString()).Contains(Query)) { Found.Add(&Action); }
				}
				if (Found.IsEmpty()) { continue; }
				const bool bExpanded = Expanded.Contains(Key) || !Query.IsEmpty();
				const bool bActive = Selected.ToString().StartsWith(Prefix);
				Files->AddSlot().Padding(0, 2)
				[
					Studio::Click(SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 7, 0)
						[Studio::Icon(bExpanded ? "Icons.ChevronDown" : "Icons.ChevronRight", bActive ? FStyleColors::AccentBlue : FStyleColors::Foreground, 12)]
						+ SHorizontalBox::Slot().FillWidth(1)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight()[Studio::Label(Title, bActive ? FStyleColors::AccentBlue : FStyleColors::ForegroundHeader, 10, true)]
							+ SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 0)[Studio::Label(Key.ToString(), FStyleColors::Foreground, 9)]
						]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Studio::Label(FString::FromInt(Found.Num()), FStyleColors::Foreground, 9)],
						[this, Key] { if (!Expanded.Remove(Key)) { Expanded.Add(Key); } BuildLibrary(); }, Def.SkillId.ToString(), FMargin(7, 5))
				];
				++Matches;
				if (!bExpanded) { continue; }
				for (const auto* Action : Found)
				{
					const FName State(*(Prefix + Action->Id.ToString()));
					const bool bHere = Selected == State;
					const FString Length = FString::Printf(TEXT("%d ms"), Action->DurationMs);
					Files->AddSlot().Padding(8, 1, 0, 1)
					[
						Studio::Surface(bHere ? FStyleColors::SelectInactive : FStyleColors::Panel, Studio::Click(SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
							[Studio::Glyph("Action", bHere ? FStyleColors::ForegroundHover : FStyleColors::Foreground, 11)]
							+ SHorizontalBox::Slot().FillWidth(1)[Studio::Label(Action->Id.ToString(), bHere ? FStyleColors::ForegroundHover : FStyleColors::ForegroundHeader)]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Studio::Label(Length, FStyleColors::Foreground, 9)],
							[this, State] { Visit(State); }, State.ToString(), FMargin(12, 5, 6, 5)), 0, true)
					];
				}
			}
		}
		if (!Matches) { Files->AddSlot().Padding(10, 12)[Studio::Label(TEXT("没有匹配的结果"), FStyleColors::Foreground)]; }
	}
}
