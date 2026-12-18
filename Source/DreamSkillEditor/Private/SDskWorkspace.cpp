// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskLivePreview.h"
#include "SDskPreview.h"
#include "SDskReplay.h"
#include "SDskTimeline.h"
#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDesktopPlatform.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskWorkspace::Button(FString Label, TFunction<void()> Action)
	{
		return SNew(SButton).Text(FText::FromString(Label)).OnClicked_Lambda([Action] { Action(); return FReply::Handled(); });
	}

	void SDskWorkspace::Construct(const FArguments&)
	{
		Status = TEXT("Open a .dsks file to load its skills, libraries, routes and performances.");
		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(5)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Open set..."), [this] { Browse(); })]
				+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Save file"), [this] { Save(); })]
				+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Undo"), [this] { if (Document->Undo()) { Refresh(); } })]
				+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Redo"), [this] { if (Document->Undo(true)) { Refresh(); } })]
				+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Validate set"), [this]
				{
					Document->Validate();
					Refresh();
					if (Document->Diagnostics().Num())
					{
						const auto& Issue = Document->Diagnostics()[0];
						Show(Issue.File, Issue.Diagnostic.Span.Line, Issue.Diagnostic.Span.Column);
					}
				})]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(INVTEXT("Apply to PIE"))
					.ToolTipText(INVTEXT("Apply the validated draft to the selected skill component in PIE without saving."))
					.IsEnabled_Lambda([this] { return Document->Valid(); })
					.OnClicked_Lambda([this]
					{
						if (Document->Valid()) { ApplyToPIE(Document->Set(), Status); }
						return FReply::Handled();
					})
				]
				+ SHorizontalBox::Slot().FillWidth(1).Padding(12, 0).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text_Lambda([this]
					{
						return FText::FromString(Document->Current() + (Document->Dirty(Document->Current()) ? TEXT(" *") : TEXT("")));
					}).ToolTipText_Lambda([this] { return FText::FromString(Document->Root()); })
				]
			]
			+ SVerticalBox::Slot().FillHeight(1)
			[
				SNew(SSplitter).Orientation(Orient_Vertical)
				+ SSplitter::Slot().Value(0.54f)
				[
					SNew(SSplitter)
					+ SSplitter::Slot().Value(0.135f)[SAssignNew(Files, SScrollBox)]
					+ SSplitter::Slot().Value(0.545f)
					[
						SAssignNew(Source, SMultiLineEditableTextBox)
						.Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
						.AutoWrapText(true)
						.IsReadOnly_Lambda([this] { return Document->Current().IsEmpty(); })
						.OnTextChanged_Lambda([this](const FText& Text)
						{
							if (bUpdating) { return; }
							Document->Edit(Text.ToString(), true);
							Refresh(true);
						})
						.OnCursorMoved_Lambda([this](const FTextLocation& At) { if (!bUpdating) { FollowLine(At.GetLineIndex() + 1); } })
					]
					+ SSplitter::Slot().Value(0.32f)[SAssignNew(Preview, SDskPreview)]
				]
				+ SSplitter::Slot().Value(0.46f)
				[
					SNew(SSplitter)
					+ SSplitter::Slot().Value(0.42f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()[Transport()]
						+ SVerticalBox::Slot().FillHeight(1)
						[
							SNew(SScrollBox) + SScrollBox::Slot()
							[
								SNew(SScrollBox).Orientation(Orient_Horizontal)
								+ SScrollBox::Slot().FillSize(1).MinSize(TAttribute<float>::CreateLambda([this]
							{ return Timeline ? Timeline->MinimumWidth() : 480.f; }))[SAssignNew(Timeline, SDskTimeline)]
							]
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(3)
						[
							SNew(STextBlock).AutoWrapText(true).Text_Lambda([this] { return FText::FromString(Inspector); })
						]
					]
					+ SSplitter::Slot().Value(0.29f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight().Padding(2)
						[
							SNew(STextBlock).Text(INVTEXT("Routes   /   Teal: current   Gold: attempted"))
						]
						+ SVerticalBox::Slot().FillHeight(1)[SAssignNew(Routes, SScrollBox)]
					]
					+ SSplitter::Slot().Value(0.29f)[SAssignNew(Replay, SDskReplay, Document)]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(4)
			[
				SNew(STextBlock).AutoWrapText(true).Text_Lambda([this] { return FText::FromString(Status); })
			]
			+ SVerticalBox::Slot().MaxHeight(78.f).AutoHeight()[SAssignNew(Problems, SScrollBox)]
		];
		Timeline->OnSeek = [this](int32 Time) { bPlaying = false; Seek(Time); };
		Timeline->OnPick = [this](FGuid Id) { Pick(Id); };
		Timeline->OnCommit = [this](FGuid Id, int32 Start, int32 End)
		{
			FString Error;
			if (!Document->MoveClip(Id, Start, End, Error)) { Status = Error; return; }
			Refresh();
			Pick(Id);
		};
		Replay->OnFrame = [this](const FDreamSkillSimFrame& Row)
		{
			Select(Row.State, Row.LocalMs, Row.RouteId);
			if (!Row.SourceFile.IsEmpty()) { Show(Row.SourceFile, Row.SourceLine); }
		};
	}

	bool SDskWorkspace::ConfirmDiscard() const
	{
		return !Document->Dirty() || FMessageDialog::Open(EAppMsgType::YesNo,
			INVTEXT("Discard unsaved source edits in all workspace files?")) == EAppReturnType::Yes;
	}

	void SDskWorkspace::Browse()
	{
		IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
		if (!Desktop) { Status = TEXT("Native file dialogs unavailable."); return; }
		TArray<FString> Paths;
		const FString Folder = Document->Root().IsEmpty() ? FPaths::ProjectDir() : Document->Root();
		const void* Parent = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared());
		if (Desktop->OpenFileDialog(Parent, TEXT("Open DreamSkill set"), Folder, {}, TEXT("Skill set (*.dsks)|*.dsks"), 0, Paths)
			&& Paths.Num() && ConfirmDiscard()) { Open(Paths[0]); }
	}

	bool SDskWorkspace::Open(const FString& Path)
	{
		if (!Document->Open(Path, Status)) { return false; }
		Preview->ClearBindings();
		Selected = NAME_None;
		Refresh();
		Replay->LoadExample();
		return true;
	}

	void SDskWorkspace::Save()
	{
		if (Document->Current().IsEmpty()) { return; }
		if (!Document->Dirty(Document->Current())) { Status = TEXT("Current file unchanged."); return; }
		if (!Document->Valid() && FMessageDialog::Open(EAppMsgType::YesNo, INVTEXT("Validation failed. Save this file as a draft anyway?")) != EAppReturnType::Yes) { return; }
		if (Document->Save(Status) && Status.IsEmpty()) { Status = TEXT("Saved ") + Document->Current(); }
	}

	FReply SDskWorkspace::OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event)
	{
		if (!Event.IsControlDown()) { return FReply::Unhandled(); }
		const auto Key = Event.GetKey();
		if (Key == EKeys::S) { Save(); }
		else if (Key == EKeys::O) { Browse(); }
		else if ((Key == EKeys::Z || Key == EKeys::Y) && Source->HasFocusedDescendants())
		{
			if (Document->Undo(Key == EKeys::Y || Event.IsShiftDown())) { Refresh(); }
		}
		else { return FReply::Unhandled(); }
		return FReply::Handled();
	}

	void SDskWorkspace::Refresh(bool bTyping)
	{
		Replay->ClearTrace();
		Files->ClearChildren();
		Problems->ClearChildren();
		for (const FString& File : Document->Files())
		{
			Files->AddSlot()
			[
				SNew(SButton)
				.Text_Lambda([this, File] { return FText::FromString(File + (Document->Dirty(File) ? TEXT(" *") : TEXT(""))); })
				.ButtonColorAndOpacity_Lambda([this, File] { return File == Document->Current() ? FLinearColor(0.12f, 0.52f, 0.67f) : FLinearColor::White; })
				.OnClicked_Lambda([this, File] { Show(File); return FReply::Handled(); })
			];
		}
		if (!bTyping) { Show(Document->Current()); }
		for (const auto& Issue : Document->Diagnostics())
		{
			const auto& D = Issue.Diagnostic;
			Problems->AddSlot()[Button(FString::Printf(TEXT("%s(%d,%d)   %s   %s"), *Issue.File, D.Span.Line, D.Span.Column,
				*D.Code, *D.Message), [this, Issue] { Show(Issue.File, Issue.Diagnostic.Span.Line, Issue.Diagnostic.Span.Column); })];
		}
		if (Document->Valid())
		{
			const auto& Set = Document->Set();
			Status = FString::Printf(TEXT("%s   %d sources   %d routes   %d deferred bindings   /   Draft validated"),
				*Set.SetId.ToString(), Set.Dependencies.Num(), Set.Routes.Num(), Set.DeferredBindings.Num());
			if (Selected.IsNone())
			{
				const auto States = Document->States();
				if (States.Num()) { Selected = States[0]; }
			}
		}
		else { Status = TEXT("Preview suspended. Select a diagnostic to inspect the source."); }
		Select(Selected, PositionMs);
	}

	void SDskWorkspace::Show(FString File, int32 Line, int32 Column)
	{
		if (!Document->Select(File)) { return; }
		TGuardValue<bool> Guard(bUpdating, true);
		Source->SetText(FText::FromString(Document->Text()));
		const FTextLocation At(FMath::Max(Line - 1, 0), FMath::Max(Column - 1, 0));
		Source->GoTo(At);
		Source->ScrollTo(At);
	}

	void SDskWorkspace::FollowLine(int32 Line)
	{
		if (!Document->Valid()) { return; }
		const auto& Set = Document->Set();
		for (const auto& Pair : Set.Slots)
		{
			for (const auto& Action : Pair.Value.Actions)
			{
				for (const auto& Item : Action.Clips)
				{
					const auto* Site = Set.ClipSources.Find(Item.StableId);
					if (Site && Site->File == Document->Current() && Site->Site.Line == Line)
					{
						const FName State(*(Pair.Key.ToString() + TEXT(".") + Action.Id.ToString()));
						Select(State, Item.StartMs);
						Clip = Item.StableId;
						Inspector = Item.Arguments;
						return;
					}
				}
			}
		}
		for (const auto& Route : Set.Routes)
		{
			if (Route.Edge.SourceFile == Document->Current() && Route.Edge.SourceLine == Line)
			{
				Select(Route.From, 0, Route.StableId);
				return;
			}
		}
	}
}
