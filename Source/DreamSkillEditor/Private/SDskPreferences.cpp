// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/Commands/UICommandList.h"
#include "DskSlate.h"
#include "SDskGraph.h"
#include "SDskRegisteredTracks.h"
#include "SDskReplay.h"
#include "SDskSandbox.h"
#include "SDskTimeline.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Misc/ConfigCacheIni.h"
#include "Widgets/Input/SInputKeySelector.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SScrollBox.h"

namespace UE::DreamSkill::Editor
{
	// SInputKeySelector normally clears its bound attribute on right-click. Keep the validated binding instead.
	class SStudioKeySelector final : public SInputKeySelector
	{
	public:
		virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			if (Event.GetEffectingButton() == EKeys::RightMouseButton) { return FReply::Handled(); }
			return SInputKeySelector::OnMouseButtonDown(Geometry, Event);
		}
	};

	void SDskWorkspace::SavePreferences()
	{
		Preferences.bLoop = bLoop;
		Preferences.Speed = Speed;
		Preferences.bSnap = Timeline->bSnap;
		Preferences.bMagnet = Timeline->bMagnet;
		if (bPersistPanes)
		{
			if (auto* Config = GConfig->FindConfigFile(GEditorPerProjectIni)) { Preferences.Save(*Config); }
		}
	}

	FReply SDskWorkspace::StudioKey(const FKeyEvent& Event)
	{
		const bool OnTimeline = Timeline->HasKeyboardFocus();
		if (Battle->HasKeyboardFocus() || Battle->HasFocusedDescendants() || (OnTimeline && Timeline->HasMouseCapture()))
		{
			return FReply::Unhandled();
		}

		const FKey Key = Event.GetKey();
		const FInputChord Input(Key, Event.IsShiftDown(), Event.IsControlDown(), Event.IsAltDown(), Event.IsCommandDown());
		if (Key == EKeys::F && Input.bCtrl && Input.bShift && !Input.bAlt && !Input.bCmd && bPanesReady)
		{
			if (!Event.IsRepeat()) { ReviewSources(true); }
			return FReply::Handled();
		}
		const EStudioCommand Command = Preferences.Find(Input);
		if (Command == EStudioCommand::Count)
		{
			// The timeline also has standalone key handlers. Do not fall through to an old binding.
			if (OnTimeline && (Input.bCtrl ? Key == EKeys::S : Key == EKeys::SpaceBar || Key == EKeys::Left || Key == EKeys::Right))
			{
				return FReply::Handled();
			}
			if (!Input.bCtrl || Input.bAlt || Input.bCmd || (Key != EKeys::Z && Key != EKeys::Y)) { return FReply::Unhandled(); }
			const auto Focus = FSlateApplication::Get().GetKeyboardFocusedWidget();
			if ((Focus && Focus->GetTypeAsString().Contains(TEXT("EditableText"))) || Replay->HasFocusedDescendants() ||
				Filter->HasFocusedDescendants() || SourceFilter->HasFocusedDescendants() || Details->HasFocusedDescendants() ||
				PropertyScroll->HasFocusedDescendants() || Graph->HasFocusedDescendants() || RigPending() || Registered->Pending())
			{
				return OnTimeline ? FReply::Handled() : FReply::Unhandled();
			}
			const auto& Native = FGenericCommands::Get();
			Commands->TryExecuteAction((Key == EKeys::Y || Input.bShift ? Native.Redo : Native.Undo).ToSharedRef());
			return FReply::Handled();
		}

		if (Command >= EStudioCommand::Play && !OnTimeline) { return FReply::Unhandled(); }
		if (Command >= EStudioCommand::Play && !Document->Valid()) { return FReply::Handled(); }
		if (Event.IsRepeat() && Command != EStudioCommand::Back && Command != EStudioCommand::Forward) { return FReply::Handled(); }
		StudioAction(Command).Execute();
		return FReply::Handled();
	}

	TSharedRef<SWidget> SDskWorkspace::PreferencesPane()
	{
		const TWeakPtr<SDskWorkspace> Owner = SharedThis(this);
		const auto Rows = SNew(SVerticalBox);
		const auto Notice = SNew(STextBlock).Font(Studio::Font(9)).AutoWrapText(true).Text(INVTEXT("点击右侧按键录入，Esc 取消。"));
		for (int32 I = 0; I < int32(EStudioCommand::Count); ++I)
		{
			const EStudioCommand Command = EStudioCommand(I);
			if (Command == EStudioCommand::Open || Command == EStudioCommand::Play)
			{
				Rows->AddSlot().AutoHeight().Padding(0, 6)
					[Studio::Label(Command == EStudioCommand::Open ? TEXT("工作区") : TEXT("仅时间轴聚焦时"), FStyleColors::AccentBlue, 10, true)];
			}
			Rows->AddSlot().AutoHeight().Padding(1, 2)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Studio::Label(FStudioPreferences::Title(Command))]
				+ SHorizontalBox::Slot().FillWidth(1.5f)
				[
					SNew(SStudioKeySelector).KeySelectionText(INVTEXT("请按新组合键"))
					.ToolTipText(FText::FromString(TEXT("默认  ") + FStudioPreferences::Default(Command).GetInputText().ToString()))
					.SelectedKey_Lambda([Owner, Command]
					{
						if (const auto Panel = Owner.Pin()) { return Panel->Preferences.Chord(Command); }
						return FInputChord();
					})
					.OnKeySelected_Lambda([Owner, Command, Notice](const FInputChord& Input)
					{
						if (const auto Panel = Owner.Pin())
						{
							FString Error;
							if (!Panel->Preferences.Bind(Command, Input, Error)) { Notice->SetText(FText::FromString(Error)); return; }
							Panel->SavePreferences();
							Notice->SetText(INVTEXT("快捷键已更新。"));
						}
					})
				]
			];
		}
		Rows->AddSlot().AutoHeight().Padding(0, 8)[Notice];
		Rows->AddSlot().AutoHeight()[SNew(STextBlock).Font(Studio::Font(9)).AutoWrapText(true)
			.Text(INVTEXT("使用 Ctrl 或 Ctrl+Shift 加字母或回车。时间轴也支持单个字母、空格或左右方向键。剪贴板和撤销等编辑键保留。"))];
		Rows->AddSlot().AutoHeight().Padding(0, 6)[Studio::Tool("Icons.Refresh", TEXT("恢复默认快捷键"), [Owner, Notice]
		{
			if (const auto Panel = Owner.Pin())
			{
				Panel->Preferences.ResetKeys();
				Panel->SavePreferences();
				Notice->SetText(INVTEXT("已恢复默认快捷键。"));
			}
		})];
		Rows->AddSlot().AutoHeight()[SNew(STextBlock).Font(Studio::Font(9)).AutoWrapText(true)
			.Text(INVTEXT("本机记住当前项目的布局、快捷键和时间轴上的循环、速度、磁吸及帧吸附设置。"))];
		return SNew(SBox).WidthOverride(320.f).MaxDesiredHeight(450.f)
			[SNew(SScrollBox) + SScrollBox::Slot().Padding(10, 4, 10, 10)[Rows]];
	}
}
