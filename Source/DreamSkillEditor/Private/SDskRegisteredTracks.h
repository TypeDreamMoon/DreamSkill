// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillTrack.h"
#include "DskSkillProperties.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

class SScrollBox;

namespace UE::DreamSkill::Editor
{
	class SDskWorkspace;
	class FTracksUICapture;

	class SDskRegisteredLanes final : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskRegisteredLanes) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&);
		TArray<FDreamSkillTrack> Rows;
		FName Selected;
		int32 Time = 0, Duration = 0;
		TFunction<void(FName, int32)> OnPick;
		virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;

	private:
		friend class FTracksUICapture;
		static constexpr float Left = 152.f, RowHeight = 38.f, Ruler = 26.f, Right = 12.f;
		virtual FVector2D ComputeDesiredSize(float) const override;
		virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
			int32, const FWidgetStyle&, bool) const override;
		virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
		virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
		int32 TimeAt(const FGeometry&, float X) const;
	};

	/** No provider pointer or callback survives a sample. A sheet is bound to one source and registry revision. */
	class SDskRegisteredTracks final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskRegisteredTracks) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&, TSharedRef<SDskWorkspace> InOwner);
		void Configure(FName State);
		void Seek(int32 Ms);
		void ResetSheet();
		bool Pending() const { return !Edits.IsEmpty() || bEditedId; }
		void Poll();

	private:
		friend class FTracksUICapture;
		virtual void Tick(const FGeometry&, double Now, float Delta) override;
		void Catalog();
		void Select(FName Id, int32 Ms);
		void Begin(FName Type, int32 Version);
		void BuildForm();
		void LoadSelection();
		void Apply();
		void Reveal();
		const FDreamSkillTrack* SelectedTrack() const;
		TWeakPtr<SDskWorkspace> Owner;
		TSharedPtr<SDskRegisteredLanes> Lanes;
		TSharedPtr<SScrollBox> Types, Fields;
		FName Current, SheetState;
		FDreamSkillTrackSchema Schema;
		FSkillProperties Sheet;
		TMap<int32, FString> Edits;
		uint64 CatalogRevision = 0, SheetRevision = 0;
		FString Name, Message, Sample;
		bool bEditedId = false, bCreating = false, bReady = false;
	};
}
