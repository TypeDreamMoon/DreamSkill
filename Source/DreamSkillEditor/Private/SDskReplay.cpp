// Copyright DreamMoon. All Rights Reserved.

#include "SDskReplay.h"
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
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Text(INVTEXT("Run inputs")).OnClicked_Lambda([this] { Run(false); return FReply::Handled(); })]
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Text(INVTEXT("+ Frame")).OnClicked_Lambda([this] { Run(true); return FReply::Handled(); })]
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Text(INVTEXT("Prev")).OnClicked_Lambda([this] { Jump(Current - 1); return FReply::Handled(); })]
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Text(INVTEXT("Next")).OnClicked_Lambda([this] { Jump(Current + 1); return FReply::Handled(); })]
			]
			+ SVerticalBox::Slot().FillHeight(0.42f)
			[
				SAssignNew(Script, SMultiLineEditableTextBox)
				.Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
				.ToolTipText(INVTEXT("One round per line. Time in ms, input IDs and optional Stamina=20, Before.Stamina=0, Grant=Perfect, Distance=200, Tag=State.Dead or Reject=Cost."))
				.OnTextChanged_Lambda([this](const FText&) { ClearTrace(); })
			]
			+ SVerticalBox::Slot().FillHeight(0.58f).Padding(0, 4)[SAssignNew(Events, SScrollBox)]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).AutoWrapText(true).Text_Lambda([this] { return FText::FromString(Details); })
			]
		];
	}

	void SDskReplay::LoadExample()
	{
		ClearTrace();
		const auto& Set = Document->Set();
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
		Details = TEXT("Input rounds in ms. Simulation covers routes and costs. Target enemy at 200 cm, HP 50/100.");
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
			Events->AddSlot()
			[
				SNew(SButton).Text(FText::FromString(Caption))
				.ButtonColorAndOpacity_Lambda([this, I] { return Current == I ? FLinearColor(0.1f, 0.5f, 0.75f) : FLinearColor::White; })
				.OnClicked_Lambda([this, I] { Jump(I); return FReply::Handled(); })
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
		Details = FString::Printf(TEXT("%lld ms   Cast %d.%d   Local %d ms   Command %llu   Candidates %d   Consumed %d\n"),
			Row.Now, Row.Execution, Row.Generation, Row.LocalMs, Row.CommandId, Row.Candidates, Row.Consumed);
		for (int32 I = 0; I < Row.Submitted.Num(); ++I)
		{
			Details += FString::Printf(TEXT("%s #%llu   "), *Row.Commands[I].ToString(), Row.Submitted[I]);
		}
		for (FName Window : Row.OpenWindows) { Details += Window.ToString() + TEXT(" open   "); }
		for (const auto& Pair : Row.Resources) { Details += FString::Printf(TEXT("%s %g   "), *Pair.Key.ToString(), Pair.Value); }
		if (OnFrame) { OnFrame(Row); }
	}
}
