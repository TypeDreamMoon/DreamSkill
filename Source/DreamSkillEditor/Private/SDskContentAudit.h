// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskProductionAudit.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class SSearchBox;
class SMultiLineEditableTextBox;

namespace UE::DreamSkill::Editor
{
	class SDskWorkspace;
	namespace Tests { class FProductionWorkspace; }

	class SDskContentAudit final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskContentAudit) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&, TSharedRef<SDskWorkspace> Owner);
		void InspectCurrent(bool bAtCaret);

	private:
		friend class Tests::FProductionWorkspace;
		enum class EMode : uint8 { Sets, Issues, References, Impact };
		struct FItem
		{
			FString Caption, Description, Entry;
			Compiler::FReferenceSite Source, Definition;
			bool bError = false;
		};
		using FRow = TSharedPtr<FItem>;
		TWeakPtr<SDskWorkspace> Owner;
		TSharedPtr<SSearchBox> Search;
		TSharedPtr<SMultiLineEditableTextBox> Excerpt;
		void ShowExcerpt(const Compiler::FReferenceSite& Site);
		TSharedPtr<SListView<FRow>> List;
		TArray<FRow> Rows;
		Compiler::FSourceCollection Snapshot;
		Compiler::FProductionAudit Audit;
		Compiler::FReferenceSite Location;
		FString Filter, Summary, Status, Directory, ImpactFile;
		EMode Mode = EMode::Sets;
		bool bCheckAssets = false, bRunning = false;
		void Check(const FString& Path);
		void Choose();
		void Export();
		void Rebuild();
		void Switch(EMode NewMode);
		void Impact(const FString& Path);
		void Navigate(const Compiler::FReferenceSite& Site, FString Entry);
		void OpenRow(FRow Item);
		TSharedRef<ITableRow> Row(FRow Item, const TSharedRef<STableViewBase>& Parent);
		TSharedRef<SWidget> ModeButton(EMode Value, const TCHAR* Label);
	};
}
