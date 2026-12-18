// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskWorkspace.h"
#include "Widgets/SCompoundWidget.h"

class SMultiLineEditableTextBox;
class SScrollBox;

namespace UE::DreamSkill::Editor
{
	class SDskTimeline;
	class SDskPreview;
	class SDskReplay;

	class SDskWorkspace final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskWorkspace) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&);
		bool ConfirmDiscard() const;
		bool Open(const FString& Path);
#if WITH_DEV_AUTOMATION_TESTS
		friend class FWorkspaceCapture;
#endif

	private:
		TSharedRef<SWidget> Button(FString Label, TFunction<void()> Action);
		TSharedRef<SWidget> Actions();
		TSharedRef<SWidget> Transport();
		virtual FReply OnPreviewKeyDown(const FGeometry&, const FKeyEvent&) override;
		void Browse();
		void Save();
		void Refresh(bool bTyping = false);
		void Show(FString File, int32 Line = 1, int32 Column = 1);
		void FollowLine(int32 Line);
		void Pick(FGuid Id, bool bDefinition = false);
		void Select(FName State, int32 AtMs, FGuid Via = {});
		void DrawRoutes(FGuid Via);
		void Seek(int32 AtMs);
		void TogglePlay();
		EActiveTimerReturnType Play(double Now, float Delta);

		TSharedRef<FWorkspace> Document = MakeShared<FWorkspace>();
		TSharedPtr<SMultiLineEditableTextBox> Source;
		TSharedPtr<SScrollBox> Files, Problems, Routes;
		TSharedPtr<SDskTimeline> Timeline;
		TSharedPtr<SDskPreview> Preview;
		TSharedPtr<SDskReplay> Replay;
		FName Selected;
		FGuid Clip;
		FString Status, Inspector;
		int32 PositionMs = 0;
		bool bUpdating = false;
		bool bPlaying = false;
		double ElapsedMs = 0;
		TWeakPtr<FActiveTimerHandle> Clock;
	};
}
