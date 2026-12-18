// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "SDskPreview.h"
#include "SDskTimeline.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskWorkspace::Actions()
	{
		FMenuBuilder Menu(true, nullptr);
		TArray<FName> Names = Document->States();
		Names.Insert(TEXT("Idle"), 0);
		for (const auto& Route : Document->Set().Routes) { Names.AddUnique(Route.From); }
		for (FName Name : Names)
		{
			Menu.AddMenuEntry(FText::FromName(Name), {}, FSlateIcon(), FUIAction(FExecuteAction::CreateSPLambda(
				SharedThis(this), [this, Name] { Select(Name, 0); })));
		}
		return Menu.MakeWidget();
	}

	TSharedRef<SWidget> SDskWorkspace::Transport()
	{
		auto Step = [this](int32 Sign)
		{
			bPlaying = false;
			const double Rate = FMath::Max(Document->Set().FrameRate, 1);
			const double Frame = FMath::RoundToDouble(PositionMs * Rate / 1000.0) + Sign;
			Seek(int32(FMath::Clamp<int64>(FMath::RoundToInt64(Frame * 1000.0 / Rate), 0, MAX_int32)));
		};
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SComboButton).OnGetMenuContent(this, &SDskWorkspace::Actions)
				.ButtonContent()[SNew(STextBlock).Text_Lambda([this] { return FText::FromName(Selected); })]
			]
			+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("|<"), [this] { bPlaying = false; Seek(0); })]
			+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("-1f"), [Step] { Step(-1); })]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).Text_Lambda([this] { return bPlaying ? INVTEXT("Pause") : INVTEXT("Play"); })
				.OnClicked_Lambda([this] { TogglePlay(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("+1f"), [Step] { Step(1); })]
			+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("-"), [this] { Timeline->Zoom(0.67f); })]
			+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("+"), [this] { Timeline->Zoom(1.5f); })]
			+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Definition"), [this] { Pick(Clip, true); })];
	}

	void SDskWorkspace::Seek(int32 AtMs)
	{
		const auto* Action = Document->FindAction(Selected);
		const int32 End = Action ? Action->DurationMs : 0;
		PositionMs = FMath::Clamp(AtMs, 0, End);
		Timeline->Seek(PositionMs);
		Preview->Sample(Selected, PositionMs, End);
	}

	void SDskWorkspace::TogglePlay()
	{
		if (bPlaying) { bPlaying = false; return; }
		const auto* Action = Document->FindAction(Selected);
		if (!Action || !Action->DurationMs) { return; }
		bPlaying = true;
		ElapsedMs = PositionMs == Action->DurationMs ? 0 : PositionMs;
		if (!Clock.IsValid())
		{
			Clock = RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SDskWorkspace::Play));
		}
	}

	EActiveTimerReturnType SDskWorkspace::Play(double Now, float Delta)
	{
		const auto* Action = Document->FindAction(Selected);
		if (bPlaying && Action)
		{
			ElapsedMs = FMath::Min(ElapsedMs + Delta * 1000.0, double(Action->DurationMs));
			Seek(int32(ElapsedMs));
			if (PositionMs < Action->DurationMs) { return EActiveTimerReturnType::Continue; }
		}
		bPlaying = false;
		Clock.Reset();
		return EActiveTimerReturnType::Stop;
	}

	void SDskWorkspace::Pick(FGuid Id, bool bDefinition)
	{
		const auto* Mapping = Document->Set().ClipSources.Find(Id);
		if (!Mapping) { return; }
		Clip = Id;
		bPlaying = false;
		const auto& Site = bDefinition && !Mapping->DefinitionFile.IsEmpty() ? Mapping->Definition : Mapping->Site;
		Show(bDefinition && !Mapping->DefinitionFile.IsEmpty() ? Mapping->DefinitionFile : Mapping->File, Site.Line, Site.Column);
		if (const auto* Action = Document->FindAction(Selected))
		{
			for (const auto& Item : Action->Clips)
			{
				if (Item.StableId != Id) { continue; }
				Seek(Item.StartMs);
				Inspector = Mapping->Start + (Mapping->End.IsEmpty() ? FString() : TEXT(" .. ") + Mapping->End)
					+ TEXT("   /   ") + FString::FromInt(Item.StartMs) + TEXT(" ms");
				if (Item.EndMs >= 0) { Inspector += TEXT(" .. ") + FString::FromInt(Item.EndMs) + TEXT(" ms"); }
				Inspector += TEXT("   ") + Item.Arguments;
				if (!Mapping->DefinitionFile.IsEmpty()) { Inspector += TEXT("   /   Shared: ") + Mapping->DefinitionFile; }
				break;
			}
		}
	}

	void SDskWorkspace::Select(FName State, int32 AtMs, FGuid Via)
	{
		bPlaying = false;
		Selected = State;
		Clip.Invalidate();
		Inspector = TEXT("Drag a clip or its right edge. Hold Shift for milliseconds. Click a label to locate source.");
		Timeline->Populate(Document->FindAction(State), Document->Set().FrameRate);
		Seek(AtMs);
		DrawRoutes(Via);
	}

	void SDskWorkspace::DrawRoutes(FGuid Via)
	{
		Routes->ClearChildren();
		for (const auto& Route : Document->Set().Routes)
		{
			const bool bChosen = Via.IsValid() && Via == Route.StableId;
			if (Route.From != Selected && !bChosen) { continue; }
			const auto& Edge = Route.Edge;
			const FString Caption = (bChosen ? TEXT("* ") : TEXT("")) + Edge.Id.ToString()
				+ (Route.bOverride ? TEXT(" (override)") : TEXT(""));
			FString Rule = Edge.Trigger.ToString();
			if (!Edge.Window.IsNone()) { Rule += TEXT(" in ") + Edge.Window.ToString(); }
			if (!Edge.Guard.IsEmpty()) { Rule += TEXT(" if ") + Edge.Guard; }
			if (!Edge.Fallback.IsNone()) { Rule += TEXT(" else ") + Edge.Fallback.ToString(); }
			Rule += TEXT("  /  ") + StaticEnum<EDreamSkillPriority>()->GetNameStringByValue(int64(Edge.Priority));
			Routes->AddSlot().Padding(0, 2)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()[Button(Route.From.ToString(), [this, From = Route.From] { Select(From, 0); })]
					+ SHorizontalBox::Slot().FillWidth(1)
					[
						SNew(SButton).Text(FText::FromString(Caption))
						.ToolTipText(FText::FromString(Edge.SourceFile + TEXT("  ") + FString::FromInt(Edge.SourceLine)))
						.ButtonColorAndOpacity(bChosen ? FLinearColor(0.1f, 0.55f, 0.75f) : FLinearColor(0.37f, 0.44f, 0.52f))
						.OnClicked_Lambda([this, Edge] { Show(Edge.SourceFile, Edge.SourceLine); return FReply::Handled(); })
					]
					+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("> ") + Edge.Target.ToString(), [this, Target = Edge.Target]
					{
						Select(Target == TEXT("End") ? FName(TEXT("Idle")) : Target, 0);
					})]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(4)[SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(Rule))]
			];
		}
		Routes->ScrollToStart();
	}
}
