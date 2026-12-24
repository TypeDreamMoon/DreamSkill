// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskVariant.h"
#include "Widgets/SCompoundWidget.h"

class SEditableTextBox;
class SMultiLineEditableTextBox;
class SScrollBox;

namespace UE::DreamSkill::Editor
{
	namespace Tests { class FVariantPanelTest; class FProductionWorkspace; }

	class SDskVariantPanel final : public SCompoundWidget
	{
	public:
		DECLARE_DELEGATE_TwoParams(FOnCreated, const FString&, FName);
		SLATE_BEGIN_ARGS(SDskVariantPanel) : _Selection(NAME_None), _CanCreate(true) {}
			SLATE_ARGUMENT(TSharedPtr<FWorkspace>, Workspace)
			SLATE_ATTRIBUTE(FName, Selection)
			SLATE_ATTRIBUTE(bool, CanCreate)
			SLATE_EVENT(FOnCreated, OnCreated)
		SLATE_END_ARGS()
		void Construct(const FArguments& Args);
		virtual void Tick(const FGeometry& Geometry, double Now, float Delta) override;
		bool HasPending() const { return bEdited; }
		void ResetDraft();

	private:
#if WITH_DEV_AUTOMATION_TESTS
		friend class Tests::FVariantPanelTest;
		friend class Tests::FProductionWorkspace;
#endif
		TWeakPtr<FWorkspace> Document;
		TAttribute<FName> Selection;
		TAttribute<bool> CanCreate;
		FOnCreated OnCreated;
		TSharedPtr<SEditableTextBox> SkillId, SetId;
		TSharedPtr<SMultiLineEditableTextBox> Editor, Comparison;
		TSharedPtr<SScrollBox> Members, NumericFields;
		bool bRefreshNumbers = false;
		void BuildNumbers();
		Variants::FCatalog Base;
		Variants::FRequest Request;
		Variants::FPlan Plan;
		FName LastState;
		FGuid LastSession;
		FString LastVersion, Message;
		int32 Current = INDEX_NONE;
		bool bFilling = false, bEdited = false, bSuccess = false;

		bool CurrentSource() const;
		void ReadSelection();
		void SelectMember(int32 Index);
		void ToggleMember(int32 Index, bool Enable);
		void InvalidatePreview();
		void Preview();
		void Create();
	};
}
