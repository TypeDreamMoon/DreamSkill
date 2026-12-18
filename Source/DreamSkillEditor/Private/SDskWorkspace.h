// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskWorkspace.h"
#include "Widgets/SCompoundWidget.h"

class SMultiLineEditableTextBox;
class SScrollBox;
class SSearchBox;

namespace UE::DreamSkill::Editor
{
	namespace Tests { class FStudioWorkflow; }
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
		friend class Tests::FStudioWorkflow;
#endif

	private:
		TSharedRef<SWidget> Button(FString Label, TFunction<void()> Action);
		enum class EView { Preview, Graph, Source };
		enum class ESide { Details, Replay };
		TSharedRef<SWidget> HeaderBar();
		TSharedRef<SWidget> Browser();
		TSharedRef<SWidget> Center();
		TSharedRef<SWidget> RightPane();
		TSharedRef<SWidget> Welcome();
		TSharedRef<SWidget> Tab(FString Title, FName Icon, TFunction<bool()> Active, TFunction<void()> Choose);
		TSharedRef<SWidget> Actions();
		void BuildLibrary();
		void BuildDetails();
		void EditTiming(FGuid Id, int32 Start, int32 End);
		void Reveal(FString File, int32 Line = 1, int32 Column = 1);
		void CheckSet();
		void OpenExample();
		void Visit(FName State);
		void StepFrame(int32 Direction);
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
		TSharedPtr<SScrollBox> Files, Problems, Routes, Details, Horizontal;
		TSharedPtr<SSearchBox> Filter;
		TSet<FName> Expanded;
		EView ViewMode = EView::Preview;
		ESide Side = ESide::Details;
		bool bFiles = false, bLoop = false;
		float Speed = 1.f;
		TSharedPtr<SDskTimeline> Timeline;
		TSharedPtr<SDskPreview> Preview;
		TSharedPtr<SDskReplay> Replay;
		FName Selected;
		FGuid Clip;
		FString Status;
		int32 Caret = 1, ActionCount = 0;
		int32 PositionMs = 0;
		bool bUpdating = false;
		bool bPlaying = false;
		double ElapsedMs = 0;
		TWeakPtr<FActiveTimerHandle> Clock;
	};
}
