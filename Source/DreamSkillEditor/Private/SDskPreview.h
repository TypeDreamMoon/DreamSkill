// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

class SBox;
class USkeletalMesh;
class UAnimSequence;

namespace UE::DreamSkill::Editor
{
	class SDskPreviewViewport;

	class SDskPreview final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskPreview) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&);
		void Sample(FName Action, int32 AtMs, int32 DurationMs);
		void ClearBindings();
#if WITH_DEV_AUTOMATION_TESTS
		bool BindPreview(USkeletalMesh* Mesh, UAnimSequence* Sequence);
#endif

	private:
		TSharedPtr<SDskPreviewViewport> View;
		TSharedPtr<SBox> Host;
		FName Current;
		float Phase = 0.f;
		FText Message;
	};
}
