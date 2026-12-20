// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskBatch.h"
#include "Widgets/SCompoundWidget.h"

class SEditableTextBox;
class SButton;
class SScrollBox;
class STextBlock;

namespace UE::DreamSkill::Editor
{
	class SDskBatch final : public SCompoundWidget
	{
	public:
		DECLARE_DELEGATE_OneParam(FChanged, FName);
		SLATE_BEGIN_ARGS(SDskBatch) : _CanEdit(true) {}
			SLATE_EVENT(FChanged, OnChanged)
			SLATE_ATTRIBUTE(bool, CanEdit)
		SLATE_END_ARGS()
		void Construct(const FArguments& Args);
		void Refresh(TSharedRef<FWorkspace> InDocument, FName InState);

	private:
		void Rebuild();
		void InvalidatePlan();
		void Notify(const FString& Text, bool bError = false);
		bool Current();
		void Copy();
		void Review(Batch::EOperation Op);
		void Apply();
		void UpdateCount();
		TSharedRef<SWidget> Command(FName ButtonId, FString Caption, TFunction<void()> Fn);
		FChanged OnChanged;
		TAttribute<bool> CanEdit;
		TSharedPtr<FWorkspace> Document;
		TSharedPtr<SScrollBox> Clips, Targets;
		TSharedPtr<STextBlock> Summary, Status, ClipboardLabel;
		TSharedPtr<SEditableTextBox> TimeInput, NameInput;
		TSharedPtr<SButton> ApplyButton;
		FGuid Session;
		FString Version;
		Batch::FSelection Selection;
		Batch::FClipboard Clipboard;
		Batch::FPlan Plan;
	};
}
