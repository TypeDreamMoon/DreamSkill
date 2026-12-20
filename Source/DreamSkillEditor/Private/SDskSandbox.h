// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "DreamSkillSandboxTypes.h"
#include "InputCoreTypes.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SCompoundWidget.h"

class SImage;

namespace UE::DreamSkill::Sandbox { class FSession; }

namespace UE::DreamSkill::Editor
{
	class FWorkspace;

	class SDskSandbox final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskSandbox) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&, TSharedPtr<FWorkspace> InDocument);
		virtual ~SDskSandbox() override;
		void ChangeDocument();
		void Stop();

	private:
#if WITH_DEV_AUTOMATION_TESTS
		friend class FSandboxUICapture;
#endif
		struct FBinding
		{
			const TCHAR* Label;
			FKey Key;
			Sandbox::ECommand Command;
			FVector2D Axis = FVector2D::ZeroVector;
		};

		void Start();
		void Reset();
		void Seek(int32 AtMs);
		bool Pump(float Delta);
		bool CanControl() const;
		void UpdateOutput();
		void SetDefaults();
		void ReleaseKeys();
		void OnAppActivation(bool Active);
		void Move();
		void Activate(Sandbox::ECommand Command);
		bool Press(FKey Key);
		FReply Mouse(const FGeometry&, const FPointerEvent&);
		virtual bool SupportsKeyboardFocus() const override { return true; }
		virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent&) override;
		virtual FReply OnKeyUp(const FGeometry&, const FKeyEvent&) override;
		virtual void OnFocusLost(const FFocusEvent&) override;
		TSharedRef<SWidget> Transport();
		TSharedRef<SWidget> Settings();
		TSharedRef<SWidget> Controls();
		TSharedRef<SWidget> Monitor();
		TSharedRef<SWidget> SlotMenu();
		FText Summary() const;
		FText Hint() const;
		FName Slot() const;
		const Sandbox::FState& State() const;

		TSharedPtr<FWorkspace> Document;
		TSharedPtr<Sandbox::FSession> Session;
		Sandbox::FConfig Config;
		FTSTicker::FDelegateHandle Ticker;
		FDelegateHandle Activation;
		FSlateBrush Brush;
		TSharedPtr<SImage> Screen;
		TArray<FBinding> Bindings;
		TSet<FKey> Held;
		int32 Listening = INDEX_NONE, ScrubMs = INDEX_NONE;
		bool bSettings = true;
		FString Message, Revision, ActiveMap;
	};
}
