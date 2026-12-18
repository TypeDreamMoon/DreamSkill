// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillSimulation.h"
#include "DskWorkspace.h"
#include "Widgets/SCompoundWidget.h"

class SMultiLineEditableTextBox;
class SScrollBox;

namespace UE::DreamSkill::Editor
{
	bool RunInputs(const FWorkspace& Workspace, const FString& Script, TArray<FDreamSkillSimFrame>& Frames, FString& Error);

	class SDskReplay final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskReplay) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&, TSharedRef<FWorkspace> Workspace);
		void ClearTrace();
		void LoadExample(FName Input = NAME_None);
		void RunExample() { Run(false); if (Frames.Num() > 1) { Jump(1); } }
		TFunction<void(const FDreamSkillSimFrame&)> OnFrame;

	private:
		#if WITH_DEV_AUTOMATION_TESTS
		friend class FWorkspaceCapture;
#endif
		void Run(bool bStep);
		void Jump(int32 Index);
		TSharedPtr<FWorkspace> Document;
		TSharedPtr<SMultiLineEditableTextBox> Script;
		TSharedPtr<SScrollBox> Events;
		TArray<FDreamSkillSimFrame> Frames;
		FString Details;
		int32 Current = INDEX_NONE;
	};
}
