// Copyright DreamMoon. All Rights Reserved.

#include "SDskReplay.h"
#include "DskSlate.h"
#include "DskPublish.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::DreamSkill::Editor
{
	bool RunInputs(const FWorkspace& Workspace, const FString& Script, TArray<FDreamSkillSimFrame>& Frames, FString& Error)
	{
		Frames.Reset();
		Error.Reset();
		if (!Workspace.Valid()) { Error = TEXT("Validate a skill set first."); return false; }
		TArray<FString> Lines;
		Script.ParseIntoArrayLines(Lines, false);
		TArray<FDreamSkillSimStep> Steps;
		for (int32 I = 0; I < Lines.Num(); ++I)
		{
			TArray<FString> Words;
			Lines[I].ParseIntoArrayWS(Words);
			if (Words.IsEmpty()) { continue; }
			auto Fail = [&](const FString& Reason)
			{
				Error = FString::Printf(TEXT("Input line %d: %s"), I + 1, *Reason);
				return false;
			};
			if (Steps.Num() >= 1024) { return Fail(TEXT("Workspace limit is 1024 rounds.")); }
			auto& Step = Steps.AddDefaulted_GetRef();
			if (!Words[0].IsNumeric() || !LexTryParseString(Step.Now, *Words[0]) || FString::Printf(TEXT("%lld"), Step.Now) != Words[0])
			{
				return Fail(TEXT("Start with whole milliseconds."));
			}
			Step.Context.TargetKind = TEXT("Enemy");
			Step.Context.DistanceCm = 200;
			Step.Context.HP = 50;
			Step.Context.MaxHP = 100;
			for (int32 J = 1; J < Words.Num(); ++J)
			{
				FString Key, Value;
				if (Words[J].Len() >= NAME_SIZE) { return Fail(TEXT("Name too long.")); }
				if (!Words[J].Split(TEXT("="), &Key, &Value))
				{
					Step.Commands.Add(FName(*Words[J]));
					continue;
				}
				if (Value.IsEmpty() || Key.IsEmpty()) { return Fail(TEXT("Expected name=value.")); }
				if (Key == TEXT("Grant")) { Step.Grants.Add(FName(*Value)); }
				else if (Key == TEXT("Reject")) { Step.Reject = FName(*Value); }
				else if (Key == TEXT("Tag")) { Step.Context.Tags.Add(FName(*Value)); }
				else
				{
					float Amount;
					if (!Value.IsNumeric() || !LexTryParseString(Amount, *Value)) { return Fail(TEXT("Expected a number.")); }
					if (Key == TEXT("Distance")) { Step.Context.DistanceCm = Amount; }
					else if (Key.RemoveFromStart(TEXT("Before."))) { Step.BeforeCommit.Add(FName(*Key), Amount); }
					else { Step.Resources.Add(FName(*Key), Amount); }
				}
			}
		}
		if (Steps.IsEmpty()) { Error = TEXT("Enter at least one input round."); return false; }
		UDreamSkillSet* Set = nullptr;
		TArray<Compiler::FIssue> Issues;
		if (!Compiler::PublishSet(Workspace.Set(), TEXT("/Game/DreamSkillWorkspacePreview"), false, Set, Issues))
		{
			Error = Issues.IsEmpty() ? TEXT("Cannot create a transient preview.") : Issues[0].Diagnostic.Message;
			return false;
		}
		return FDreamSkillSimulation::Replay(*Set, Steps, Frames, Error);
	}

	void SDskReplay::Construct(const FArguments&, TSharedRef<FWorkspace> Workspace)
	{
		Document = Workspace;
		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[Studio::Surface(FStyleColors::Primary, Studio::Tool("Icons.Play", TEXT("运行"), [this] { Run(false); }, TEXT("重放输入脚本"), FStyleColors::ForegroundHover), 0, true)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(5, 0)[Studio::Tool("Icons.Plus", TEXT("追加一帧"), [this] { Run(true); }, TEXT("在脚本末尾追加一帧后重跑"))]
				+ SHorizontalBox::Slot().FillWidth(1)[SNew(SBox)]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.ChevronLeft", {}, [this] { Jump(Current - 1); }, TEXT("上一条记录"))]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.ChevronRight", {}, [this] { Jump(Current + 1); }, TEXT("下一条记录"))]
			]
			+ SVerticalBox::Slot().FillHeight(0.44f).Padding(0, 7, 0, 2)
			[
				SAssignNew(Script, SMultiLineEditableTextBox).Padding(6).AutoWrapText(true)
				.Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
				.ToolTipText(INVTEXT("One round per line. Time in ms, input IDs and optional Stamina=20, Before.Stamina=0, Grant=Perfect, Distance=200, Tag=State.Dead or Reject=Cost."))
				.OnTextChanged_Lambda([this](const FText&) { ClearTrace(); })
			]
			+ SVerticalBox::Slot().FillHeight(0.56f).Padding(0, 4)[SAssignNew(Events, SScrollBox)]
			+ SVerticalBox::Slot().AutoHeight()
			[
				Studio::Surface(FStyleColors::Recessed, SNew(STextBlock).AutoWrapText(true).Font(Studio::Font(9))
					.Text_Lambda([this] { return FText::FromString(Details); }), FMargin(8, 6), true)
			]
		];
	}

	void SDskReplay::LoadExample(FName Input)
	{
		ClearTrace();
		const auto& Set = Document->Set();
		if (!Input.IsNone() && Set.Inputs.Contains(Input))
		{
			Script->SetText(FText::FromString(TEXT("0 ") + Input.ToString() + TEXT("\n100")));
			return;
		}
		if (Set.SetId == TEXT("Training") && Set.Inputs.Contains(TEXT("IA_Step")))
		{
			Script->SetText(INVTEXT("0 IA_Step\n120 IA_Step\n200\n550"));
			return;
		}
		if (Set.Inputs.Contains(TEXT("IA_Light")) && Set.Inputs.Contains(TEXT("IA_Heavy")))
		{
			Script->SetText(INVTEXT("0 IA_Light Stamina=20 Mana=100 Energy=100 Ammo=2\n300 IA_Heavy\n420 Before.Stamina=0\n450 Stamina=20"));
			return;
		}
		TArray<FName> Inputs;
		Set.Inputs.GetKeys(Inputs);
		Inputs.Sort(FNameLexicalLess());
		Script->SetText(FText::FromString(TEXT("0 ") + (Inputs.IsEmpty() ? FString() : Inputs[0].ToString()) + TEXT(" Stamina=20 Mana=100 Energy=100 Ammo=2\n100")));
	}

	void SDskReplay::ClearTrace()
	{
		if (Events) { Events->ClearChildren(); }
		Frames.Reset();
		Current = INDEX_NONE;
		Details = TEXT("每行一轮，时间单位为毫秒。模拟目标位于 200 cm，生命值 50 / 100。");
	}

	void SDskReplay::Run(bool bStep)
	{
		FString Source = Script->GetText().ToString();
		ClearTrace();
		if (!RunInputs(*Document, Source, Frames, Details)) { return; }
		if (bStep)
		{
			const int64 Time = Frames.Last().Now + FMath::Max(1, FMath::RoundToInt(1000.f / Document->Set().FrameRate));
			Source += FString::Printf(TEXT("\n%lld"), Time);
			Script->SetText(FText::FromString(Source));
			if (!RunInputs(*Document, Source, Frames, Details)) { return; }
		}
		for (int32 I = 0; I < Frames.Num(); ++I)
		{
			const auto& Row = Frames[I];
			const FString Caption = FString::Printf(TEXT("%lld ms   %s   %s   %s"), Row.Now, *Row.State.ToString(),
				Row.Edge.IsNone() ? TEXT("") : *Row.Edge.ToString(), Row.Reason.IsNone() ? TEXT("") : *Row.Reason.ToString());
			const bool bRejected = !Row.Reason.IsNone();
			const FString Reason = bRejected ? Row.Reason.ToString() : (Row.Edge.IsNone() ? FString() : Row.Edge.ToString());
			Events->AddSlot().Padding(0, 1)
			[
				SNew(SBorder).BorderImage(&Studio::Round).Padding(0)
				.BorderBackgroundColor_Lambda([this, I] { return Current == I ? FStyleColors::SelectInactive : FStyleColors::Panel; })
				[
					Studio::Click(SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
					[Studio::Icon(bRejected ? "Icons.AlertCircle" : "Icons.FilledCircle", bRejected ? FStyleColors::Warning : FStyleColors::AccentBlue, 11)]
					+ SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(63)[Studio::Label(FString::Printf(TEXT("%lld ms"), Row.Now), FStyleColors::Foreground, 9)]]
					+ SHorizontalBox::Slot().FillWidth(1)[Studio::Label(Row.State.ToString(), FStyleColors::ForegroundHeader, 9, true)]
					+ SHorizontalBox::Slot().AutoWidth()[SNew(SBox).MaxDesiredWidth(86)[Studio::Label(Reason, bRejected ? FStyleColors::Warning : FStyleColors::Foreground, 9)]],
					[this, I] { Jump(I); }, Caption, FMargin(7, 4))
				]
			];
		}
		Jump(Frames.Num() - 1);
		Events->ScrollToEnd();
	}

	void SDskReplay::Jump(int32 Index)
	{
		if (!Frames.IsValidIndex(Index)) { return; }
		Current = Index;
		const auto& Row = Frames[Index];
		Details = FString::Printf(TEXT("施放 %d.%d    ·    命令 %llu    ·    候选 %d    ·    已消费 %d\n"),
			Row.Execution, Row.Generation, Row.CommandId, Row.Candidates, Row.Consumed);
		if (!Row.Reason.IsNone())
		{
			Details += FString::Printf(TEXT("%s  /  %s    %s:%d\n"), *Row.Edge.ToString(), *Row.Reason.ToString(), *Row.SourceFile, Row.SourceLine);
		}
		// One scroll slot per frame. The scroll box's direct child is the panel, not the event row.
		Events->ScrollDescendantIntoView(Events->GetSlot(Index).GetWidget(), false, EDescendantScrollDestination::IntoView);
		for (int32 I = 0; I < Row.Submitted.Num(); ++I)
		{
			Details += FString::Printf(TEXT("%s #%llu   "), *Row.Commands[I].ToString(), Row.Submitted[I]);
		}
		for (FName Window : Row.OpenWindows) { Details += Window.ToString() + TEXT(" 开放    "); }
		for (const auto& Pair : Row.Resources) { Details += FString::Printf(TEXT("%s %g   "), *Pair.Key.ToString(), Pair.Value); }
		if (OnFrame) { OnFrame(Row); }
	}
}
