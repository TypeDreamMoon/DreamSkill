// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class SMultiLineEditableTextBox;

namespace UE::DreamSkill::Editor
{
	class FLiveCapture;
	class FWorkspace;
	struct FLiveEvent;

	class SDskLiveDebugger final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskLiveDebugger) {}
			SLATE_ARGUMENT(TSharedPtr<FWorkspace>, Workspace)
		SLATE_END_ARGS()
		void Construct(const FArguments& Args);
		virtual void Tick(const FGeometry& Geo, double Now, float Delta) override;

	private:
		using FItem = TSharedPtr<const FLiveEvent>;
		TSharedPtr<FLiveCapture> Capture;
		TWeakPtr<FWorkspace> Document;
		TSharedPtr<SListView<FItem>> HistoryList;
		TSharedPtr<SMultiLineEditableTextBox> Detail;
		TArray<FItem> Rows;
		FString Filter, Simulation;
		uint64 Seen = MAX_uint64;
		double NextPoll = 0;
		TSharedRef<SWidget> Picker();
		TSharedRef<ITableRow> Row(FItem Item, const TSharedRef<STableViewBase>& Owner);
		void Refresh();
		void Show(FString Text);
		void Replay();
	};
}
