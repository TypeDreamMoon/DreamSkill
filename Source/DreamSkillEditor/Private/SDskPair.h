// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskPairPose.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class SBox;

namespace UE::DreamSkill::Editor
{
	namespace Tests { class FPairWorkspace; }
	class SDskPairViewport;

	/** Preview bindings belong to this workspace. Neither actor is a PIE participant. */
	class SDskPair final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskPair) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&);
		void Configure(const FDreamSkillAction* Action);
		void Sample(int32 AtMs);
		void ClearBindings();
		bool LoadExample();
		void ToggleHold(int32 Index);
		TSharedRef<SWidget> Inspector(TFunction<void()> Show);

		TFunction<void(int32)> OnJump;
		TFunction<void(int32, int32)> OnHold;
		TFunction<void(FString)> OnMessage;
		TFunction<void()> OnExample;

	private:
		friend class FWorkspaceCapture;
		friend class SDskPairViewport;
		friend class Tests::FPairWorkspace;
		struct FBinding
		{
			TStrongObjectPtr<UObject> Mesh[2], Sequence[2];
			FVector Offset = FVector::ZeroVector;
			double Yaw = 180.;
		};
		void Resume();
		void Align();
		void ResetPlacement();
		void Frame();
		void Bake();
		void Bind(int32 Index, bool bMesh, UObject* Asset);
		FDskPairSource Source(int32 Index) const;
		int32 Time(int32 Index) const { return Hold[Index] < 0 ? PositionMs : Hold[Index]; }
		TSharedRef<SWidget> Toolbar();
		TSharedRef<SWidget> Footer();
		FString Measurement() const;
		bool HasBodies() const;

		FDreamSkillAction Current;
		TMap<FGuid, TSharedPtr<FBinding>> Bindings;
		TSharedPtr<FBinding> Binding;
		TStrongObjectPtr<UObject> Templates[3];
		TSharedPtr<SBox> Host;
		TSharedPtr<SDskPairViewport> View;
		FDskPairResult Pose{};
		bool bSampled = false, bGuides = true;
		int32 Hold[2] = { INDEX_NONE, INDEX_NONE };
		int32 PositionMs = 0;
		FString Issue;
	};
}
