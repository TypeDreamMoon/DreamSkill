// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskRigEdit.h"
#include "Widgets/SCompoundWidget.h"

class SBox;

namespace UE::DreamSkill::Editor
{
	class SDskRigCurve;
	namespace Tests { class FRigPanelWorkflow; }

	class SDskRigPanel final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskRigPanel) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&);
		void Configure(TSharedPtr<FWorkspace> Doc, FName State);
		void Sample(int32 TimeMs);
		void SelectKey(FName Id);
		/** Called only after a different document was opened and the discard prompt was accepted. */
		void ResetDocument();
		bool HasPending() const { return bPending; }

		TFunction<void(int32)> OnJump;
		TFunction<void(FName)> OnPick;
		TFunction<void()> OnChanged;
		TFunction<void(FString)> OnMessage;

	private:
		friend class SDskRigCurve;
		friend class Tests::FRigPanelWorkflow;
		TSharedPtr<FWorkspace> Document;
		TSharedPtr<SBox> Body;
		TSharedPtr<SDskRigCurve> Curve;
		FName State, Requested, Selected;
		FString Fingerprint, Folder, Status;
		FDreamSkillCameraRig Rig;
		FDreamSkillCameraKey Edited;
		int32 Time = 0, Limit = 0, Channel = 0;
		bool bPending = false, bConflict = false;

		void Reload();
		void Build();
		void Report(FString Message);
		void Pick(FName Id);
		void Step(int32 Direction);
		void Add();
		void Remove();
		void Apply();
		void Publish(TArray<FDreamSkillCameraKey> Keys, FName Picked);
		TSharedRef<SWidget> Inspector();
	};
}
