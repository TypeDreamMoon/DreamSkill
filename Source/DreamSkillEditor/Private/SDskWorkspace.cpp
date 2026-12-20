// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "SDskRigPanel.h"
#include "SDskSandbox.h"
#include "DskSlate.h"
#include "DskLaneEdit.h"
#include "SDskGraph.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "SDskPreview.h"
#include "SDskPair.h"
#include "SDskReplay.h"
#include "SDskTimeline.h"
#include "SDskEffects.h"
#include "SDskRegisteredTracks.h"
#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#include "IDesktopPlatform.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskWorkspace::Button(FString Label, TFunction<void()> Action)
	{
		return Studio::Click(Studio::Label(Label), MoveTemp(Action), Label, FMargin(9, 4));
	}

	TSharedRef<SWidget> SDskWorkspace::TimelinePane()
	{
		return Studio::Surface(FStyleColors::Panel, SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Transport()]
		+ SVerticalBox::Slot().FillHeight(1)
		[
			SNew(SScrollBox) + SScrollBox::Slot()
			[
				SAssignNew(Horizontal, SScrollBox).Orientation(Orient_Horizontal)
				+ SScrollBox::Slot().FillSize(1).MinSize(TAttribute<float>::CreateLambda([this]
				{ return Timeline ? Timeline->MinimumWidth() : 480.f; }))[SAssignNew(Timeline, SDskTimeline)]
			]
		]);
	}

	void SDskWorkspace::Construct(const FArguments& Args)
	{
		Status = TEXT("打开 .dsks 技能集，或从两段连招示例开始");
		InitPanes(Args._OwnerTab);
		ChildSlot
		[
			Studio::Surface(FStyleColors::Background, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[HeaderBar()]
			+ SVerticalBox::Slot().FillHeight(1).Padding(0, 4)
			[
				SNew(SWidgetSwitcher).WidgetIndex_Lambda([this] { return Document->Root().IsEmpty() ? 0 : 1; })
				+ SWidgetSwitcher::Slot()[Welcome()]
				+ SWidgetSwitcher::Slot()[SAssignNew(DockHost, SBox)]
			]
			+ SVerticalBox::Slot().MaxHeight(78.f).AutoHeight()[SAssignNew(Problems, SScrollBox)]
			+ SVerticalBox::Slot().AutoHeight()
			[
				Studio::Surface(FStyleColors::Header, SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)[Studio::Icon("Icons.Info", FStyleColors::Foreground, 13)]
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Text_Lambda([this] { return FText::FromString(Status); }).ToolTipText_Lambda([this] { return FText::FromString(Status); })
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::AccentBlue)
					.Text_Lambda([this] { return FText::FromString(Document->Current() + (Document->Dirty(Document->Current()) ? TEXT("  *") : TEXT(""))); })
					.ToolTipText_Lambda([this] { return FText::FromString(Document->Root()); })
				], FMargin(12, 4))
			])
		];
		Timeline->OnError = [this](FString Error) { Status = MoveTemp(Error); };
		Timeline->ReadViewPolicy = [this] { return Preview->ViewPolicy(); };
		Timeline->ReadSpaceDemo = [this](int32 At) { return Preview->SpaceSample(At); };
		Preview->OnPolicyChanged = [this]
		{
			Timeline->Invalidate(EInvalidateWidgetReason::Paint);
			Effects->Invalidate(EInvalidateWidgetReason::Paint);
		};
		Timeline->OnChannelAsset = [this](const FAssetData& Data, int32 Time, FName Channel) { DropAsset(Data, Time, Channel); };
		Timeline->OnChangeChannel = [this](FGuid Id, FName Target)
		{
			bPlaying = false;
			FString Error;
			if (!ChangeAnimationChannel(*Document, Selected, Id, Target, Error)) { Status = Error; return; }
			Refresh();
			Pick(Id);
			Status = TEXT("已切换动画通道    ·    ") + Target.ToString() + TEXT("    ·    Ctrl+Z 撤销");
		};
		Timeline->OnAsset = [this](const FAssetData& Data, int32 Time) { DropAsset(Data, Time); };
		Timeline->OnMenu = [this](int32 Time) { return InsertMenu(Time); };
		Timeline->OnSeek = [this](int32 Time) { bPlaying = false; Seek(Time); };
		Timeline->OnPick = [this](FGuid Id)
		{
			if (Id.IsValid()) { Pick(Id); }
			else { Clip.Invalidate(); BuildDetails(); }
		};
		Timeline->OnBatchMove = [this](TArray<FGuid> Ids, int32 Delta) { ShiftClips(MoveTemp(Ids), Delta); };
		Timeline->OnShot = [this](FDskCameraMarker Shot)
		{
			bPlaying = false;
			if (Shot.ClipId.IsValid()) { Timeline->SetSelection({Shot.ClipId}); Pick(Shot.ClipId); }
			else
			{
				Timeline->SetSelection({});
				Clip.Invalidate();
				BuildDetails();
				FocusPane(EPane::Details);
				if (!Shot.SourceFile.IsEmpty()) { Show(Shot.SourceFile, Shot.SourceLine); BuildLibrary(); }
			}
			FocusPane(EPane::Preview);
			Seek(Shot.StartMs);
			Preview->FollowCamera(true);
			Status = FString::Printf(TEXT("%s    ·    %d ms    ·    %s   第 %d 行"), *Shot.Label, Shot.StartMs, *Shot.SourceFile, Shot.SourceLine);
		};
		Timeline->OnCommand = [this](EClipCommand Command) { TimelineCommand(Command); };
		Timeline->OnCommit = [this](FGuid Id, int32 Start, int32 End) { EditTiming(Id, Start, End); };
		Replay->OnFrame = [this](const FDreamSkillSimFrame& Row)
		{
			FocusPane(EPane::Replay);
			Select(Row.State, Row.LocalMs, Row.RouteId);
			if (!Row.SourceFile.IsEmpty()) { Show(Row.SourceFile, Row.SourceLine); BuildLibrary(); }
		};
	}

	bool SDskWorkspace::ConfirmDiscard() const
	{
		return (!Document->Dirty() && !PendingProperties() && !RigPending() && !Registered->Pending()) || FMessageDialog::Open(EAppMsgType::YesNo,
			INVTEXT("放弃未保存的源码和未应用的技能、注册轨道和摄影机属性？")) == EAppReturnType::Yes;
	}

	void SDskWorkspace::Browse()
	{
		IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
		if (!Desktop) { Status = TEXT("Native file dialogs unavailable."); return; }
		TArray<FString> Paths;
		const FString Folder = Document->Root().IsEmpty() ? FPaths::ProjectDir() : Document->Root();
		const void* Parent = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared());
		if (Desktop->OpenFileDialog(Parent, TEXT("打开 DreamSkill 技能集"), Folder, {}, TEXT("Skill set (*.dsks)|*.dsks"), 0, Paths)
			&& Paths.Num() && ConfirmDiscard()) { Open(Paths[0]); }
	}

	bool SDskWorkspace::Open(const FString& Path)
	{
		if (!Document->Open(Path, Status)) { return false; }
		Battle->ChangeDocument();
		Properties.Reset();
		PropertyScroll->ClearChildren();
		bSkillSheet = false;
		Preview->ClearBindings();
		Paired->ClearBindings();
		Rig->ResetDocument();
		Registered->ResetSheet();
		RigSequence.Reset();
		RigReport.Reset();
		Selected = NAME_None;
		PositionMs = 0;
		Expanded.Reset();
		if (!bPanesReady) { RestorePanes(false); }
		if (!Document->Valid()) { FocusPane(EPane::Files); FocusPane(EPane::Source); }
		else if (!bPersistPanes) { FocusPane(EPane::Preview); FocusPane(EPane::Details); }
		Filter->SetText(FText::GetEmpty());
		SourceFilter->SetText(FText::GetEmpty());
		Timeline->ClearLaneOrders();
		Timeline->Zoom(0);
		Horizontal->ScrollToStart();
		Refresh();
		Replay->LoadExample();
		return true;
	}

	void SDskWorkspace::Save()
	{
		if (Registered->Pending()) { FocusPane(EPane::Registered); Status = TEXT("保存前请应用或重载注册轨道属性。"); return; }
		if (RigPending()) { FocusPane(EPane::Rig); Status = TEXT("保存前请应用或还原摄影机关键帧。"); return; }
		if (bSkillSheet && PendingProperties()) { Status = TEXT("请先应用技能属性，或重载后再保存。"); return; }
		if (Document->Current().IsEmpty()) { return; }
		if (!Document->Dirty(Document->Current())) { Status = TEXT("Current file unchanged."); return; }
		if (!Document->Valid() && FMessageDialog::Open(EAppMsgType::YesNo, INVTEXT("Validation failed. Save this file as a draft anyway?")) != EAppReturnType::Yes) { return; }
		if (Document->Save(Status) && Status.IsEmpty()) { Status = TEXT("Saved ") + Document->Current(); }
	}

	void SDskWorkspace::SaveAll()
	{
		if (Registered->Pending()) { FocusPane(EPane::Registered); Status = TEXT("保存前请应用或重载注册轨道属性。"); return; }
		if (RigPending()) { FocusPane(EPane::Rig); Status = TEXT("保存前请应用或还原摄影机关键帧。"); return; }
		if (PendingProperties()) { InspectSkill(true); Status = TEXT("请先应用或重载技能属性。"); return; }
		if (!Document->Dirty()) { Status = TEXT("所有文件都已保存。"); return; }
		FString Result;
		if (Document->SaveAll(Result) && Result.IsEmpty()) { Result = TEXT("已保存并重新校验全部技能文件。"); }
		Status = MoveTemp(Result);
	}

	FReply SDskWorkspace::OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event)
	{
		if (Battle->HasKeyboardFocus() || Battle->HasFocusedDescendants()) { return FReply::Unhandled(); }
		if (Timeline->HasKeyboardFocus() && Timeline->HasMouseCapture()) { return FReply::Unhandled(); }
		if (!Event.IsControlDown())
		{
			if (!Document->Valid() || !Timeline->HasKeyboardFocus()) { return FReply::Unhandled(); }
			if (Event.GetKey() == EKeys::SpaceBar) { if (!Event.IsRepeat()) { TogglePlay(); } }
			else if (Event.GetKey() == EKeys::Left) { StepFrame(-1); }
			else if (Event.GetKey() == EKeys::Right) { StepFrame(1); }
			else { return FReply::Unhandled(); }
			return FReply::Handled();
		}
		if (Event.GetKey() == EKeys::Enter) { CheckSet(); return FReply::Handled(); }
		const auto Key = Event.GetKey();
		if (Key == EKeys::S && Event.IsShiftDown()) { SaveAll(); }
		else if (Key == EKeys::S) { Save(); }
		else if (Key == EKeys::O) { Browse(); }
		else if ((Key == EKeys::Z || Key == EKeys::Y) && !Replay->HasFocusedDescendants() && !Filter->HasFocusedDescendants() && !SourceFilter->HasFocusedDescendants() && !Details->HasFocusedDescendants() && !PropertyScroll->HasFocusedDescendants() && !Graph->HasFocusedDescendants() && !RigPending() && !Registered->Pending())
		{
			if (Document->Undo(Key == EKeys::Y || Event.IsShiftDown())) { Refresh(); }
		}
		else { return FReply::Unhandled(); }
		return FReply::Handled();
	}

	void SDskWorkspace::Refresh(bool bTyping)
	{
		Replay->ClearTrace();
		ActionCount = Document->States().Num();
		Problems->ClearChildren();
		if (!bTyping) { Show(Document->Current()); }
		for (const auto& Issue : Document->Diagnostics())
		{
			const auto& D = Issue.Diagnostic;
			Problems->AddSlot()[Button(FString::Printf(TEXT("%s(%d,%d)   %s   %s"), *Issue.File, D.Span.Line, D.Span.Column,
				*D.Code, *D.Message), [this, Issue] { Reveal(Issue.File, Issue.Diagnostic.Span.Line, Issue.Diagnostic.Span.Column); })];
		}
		if (Document->Valid())
		{
			const auto& Set = Document->Set();
			Status = FString::Printf(TEXT("%s    /    %d 个文件    ·    %d 条路由    ·    %d 个资源待绑定"),
				*Set.SetId.ToString(), Set.Dependencies.Num(), Set.Routes.Num(), Set.DeferredBindings.Num());
			if (Selected.IsNone() || (!Document->FindAction(Selected) && !Set.Routes.ContainsByPredicate([this](const auto& R) { return R.From == Selected; })))
			{
				const auto States = Document->States();
				Selected = States.Num() ? States[0] : NAME_None;
				for (const auto& Route : Set.Routes)
				{
					if (Route.From == TEXT("Idle") && Document->FindAction(Route.Edge.Target)) { Selected = Route.Edge.Target; break; }
				}
			}
		}
		else { Status = TEXT("校验未通过，预览已暂停。点击诊断信息可定位源码。"); }
		Select(Selected, PositionMs);
	}

	void SDskWorkspace::Show(FString File, int32 Line, int32 Column)
	{
		if (!Document->Select(File)) { return; }
		TGuardValue<bool> Guard(bUpdating, true);
		Source->SetText(FText::FromString(Document->Text()));
		const FTextLocation At(FMath::Max(Line - 1, 0), FMath::Max(Column - 1, 0));
		Caret = Line;
		Source->GoTo(At);
		Source->ScrollTo(At);
	}

	void SDskWorkspace::FollowLine(int32 Line)
	{
		Caret = Line;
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
						bSkillSheet = false;
						Clip = Item.StableId;
						Timeline->FocusClip(Clip);
						FocusPane(EPane::Details);
						BuildDetails();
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
