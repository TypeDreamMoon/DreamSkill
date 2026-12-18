// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskSkillProperties.h"
#include "Widgets/SCompoundWidget.h"

class SExpandableArea;

namespace UE::DreamSkill::Editor
{
	namespace Tests { class FSkillPropertyRoundTrip; class FStudioWorkflow; class FEffectsWorkspace; }
	DECLARE_DELEGATE_ThreeParams(FDskPropertyReveal, FString, int32, int32);

	/** Hosted by the details scroll box. */
	class SDskSkillProperties final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskSkillProperties) {}
			SLATE_ARGUMENT(TSharedPtr<FWorkspace>, Document)
			SLATE_ARGUMENT(FName, State)
			SLATE_EVENT(FSimpleDelegate, OnApplied)
			SLATE_EVENT(FDskPropertyReveal, OnReveal)
		SLATE_END_ARGS()
		void Construct(const FArguments& Args);
		bool HasPending() const { return !Edits.IsEmpty() || !Removed.IsEmpty(); }
		TSharedPtr<SWidget> ExpandEffect(FName Id);

	private:
		friend class Tests::FSkillPropertyRoundTrip;
		friend class Tests::FStudioWorkflow;
		friend class Tests::FEffectsWorkspace;
		TMap<FName, TSharedPtr<SExpandableArea>> EffectGroups;
		TSharedRef<SWidget> Actions();
		TSharedRef<SWidget> Group(const FSkillPropertyGroup& Section);
		TSharedRef<SWidget> Reveal(int32 Node);
		void EditValue(int32 Index, const FText& Text);
		void Apply();
		TSharedPtr<FWorkspace> Document;
		FSkillProperties Sheet;
		TMap<int32, FString> Edits;
		TSet<int32> Removed;
		FString Error;
		FSimpleDelegate Applied;
		FDskPropertyReveal ShowSource;
	};
}
