// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskGraphEdit.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SEditableTextBox;

namespace UE::DreamSkill::Editor
{
	namespace Tests { class FGraphGestures; class FGraphAuthoring; }

	class SDskGraph final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskGraph) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&, TSharedRef<FWorkspace> InDocument);
		void Populate(FName Current, FGuid Via = {});
		TFunction<void(FName)> OnState;
		TFunction<void(FString, int32)> OnSource;
		TFunction<void(FName)> OnChanged;

	private:
		friend class FWorkspaceCapture;
		friend class Tests::FGraphGestures;
		friend class Tests::FGraphAuthoring;
		struct FCard
		{
			FName State;
			FVector2f Pos;
			FString Detail;
			bool bHost;
		};
		struct FWire
		{
			FGuid Id;
			int32 From, To;
			FString Name, Label, Hint;
			float Lane = 0;
		};
		enum class EGesture : uint8 { None, Pan, Move, Connect };
		static constexpr float W = 148, Top = 32, Bottom = 24;
		float H = 64.f;
		TSharedPtr<FWorkspace> Document;
		TArray<FCard> Cards;
		TArray<FWire> Wires;
		TMap<FName, TMap<FName, FVector2f>> Positions;
		FString Scope, Revision, Notice;
		FName Selected;
		FGuid Attempt;
		bool bGlobal = false, bFit = true, bManualView = false;
		FVector2f Pan = {}, Size = {}, Press = {}, Initial = {}, Cursor = {};
		float Scale = 1;
		int32 Drag = INDEX_NONE, Hover = INDEX_NONE, HoverWire = INDEX_NONE;
		EGesture Gesture = EGesture::None;
		void Rebuild();
		void Mode(bool Global);
		void Fit();
		void Zoom(float Factor, FVector2f At);
		void CancelDrag();
		FVector2f Screen(FVector2f Pos) const { return Pan + Pos * Scale; }
		FVector2f World(FVector2f Point) const { return (Point - Pan) / Scale; }
		FVector2f Pin(int32 Index, bool bOutput) const;
		int32 CardAt(FVector2f Point) const;
		int32 WireAt(FVector2f Point) const;
		TArray<FVector2f> Path(const FWire& Wire) const;
		void Reveal(FName State, FGuid Route = {});

		TSharedPtr<SBox> Form;
		TSharedPtr<SEditableTextBox> NameField, SlotField, TimeField, Destination, Trigger, Window, Priority, Guard, Fallback;
		FName Origin;
		FGuid Editing;
		FString Failure;
		bool bCreating = false, bConfirm = false, bLocked = false;
		TSharedRef<SWidget> Toolbar();
		TSharedRef<SWidget> RouteMenu();
		TSharedRef<SWidget> Field(const TCHAR* Title, TSharedPtr<SEditableTextBox>& Box, FString Value,
			TArray<FString> Choices = {}, bool bFixed = false, FString Hint = {});
		void ShowForm(FString Title, TSharedRef<SWidget> Fields);
		void NewAction();
		void ConfirmRemoveAction();
		bool bRemoveAction = false;
		void EditEdge(FGuid Route, FName From = NAME_None, FName To = NAME_None);
		void CloseForm();
		void Apply();
		void DeleteEdge();
		void Changed(FName State, FString Message);

		virtual bool SupportsKeyboardFocus() const override { return true; }
		virtual void Tick(const FGeometry&, double, float) override;
		virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
			int32, const FWidgetStyle&, bool) const override;
		virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
		virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
		virtual FReply OnMouseButtonDoubleClick(const FGeometry&, const FPointerEvent&) override;
		virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
		virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override;
		virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override;
		virtual void OnMouseLeave(const FPointerEvent&) override;
		virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent&) override;
	};
}
