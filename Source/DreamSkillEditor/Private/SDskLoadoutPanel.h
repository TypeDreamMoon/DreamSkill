// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskLoadoutPanelModel.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SScrollBox;
class SVerticalBox;

namespace UE::DreamSkill::Editor
{
	DECLARE_DELEGATE_OneParam(FOpenLoadout, const FString&);

	class SDskLoadoutPanel final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskLoadoutPanel) : _CanEdit(true) {}
			SLATE_ARGUMENT(TSharedPtr<FWorkspace>, Workspace)
			SLATE_ATTRIBUTE(bool, CanEdit)
			SLATE_EVENT(FOpenLoadout, OnOpen)
		SLATE_END_ARGS()
		void Construct(const FArguments& Args);
		virtual void Tick(const FGeometry& Geometry, double Now, float Delta) override;
		bool Pending() const;
		bool OpenManifest(const FString& AbsolutePath);
		bool Review();

	private:
		using FItem = TSharedPtr<Armory::FEntry>;
		TSharedPtr<FWorkspace> Document;
		TAttribute<bool> Editable;
		FOpenLoadout OnOpen;
		Armory::FDraft Draft;
		FItem Choice;
		TSharedPtr<SScrollBox> Navigator, MainScroll;
		TSharedPtr<SVerticalBox> Form;
		TSharedPtr<SBox> Results;
		FString Notice;
		bool bError = false;
		FGuid Session;
		bool CanDiscard() const;
		void SyncSession();
		void Start();
		void Apply();
		void Edit();
		void Add(Armory::EGroup Group);
		void Rebuild();
		void Select(FItem Entry);
		void DrawForm();
		void DrawPlan();
		TSharedRef<SWidget> Manifests();
		TSharedRef<SWidget> Selector();
		TSharedRef<SWidget> Choices(TArray<FString> Options, TFunction<void(FString)> Set);
		TSharedRef<SWidget> Field(FString Value, FString Hint, TFunction<void(FString)> Set, TArray<FString> Options = {});
	};
}
