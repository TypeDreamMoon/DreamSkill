// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskSlate.h"
#include "IDetailsView.h"
#include "IStructureDetailsView.h"
#include "PropertyEditorModule.h"
#include "UObject/StructOnScope.h"
#include "Widgets/Layout/SBox.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskWorkspace::CompiledPane()
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(10, 6)
			[
				SNew(STextBlock).Font(Studio::Font(10, true))
				.Text_Lambda([this]
				{
					return Document->Valid() && Document->FindAction(Selected)
						? FText::Format(INVTEXT("{0}    ·    编译结果（只读）"), FText::FromName(Selected))
						: INVTEXT("请选择已通过校验的动作");
				})
			]
			+ SVerticalBox::Slot().FillHeight(1)[SAssignNew(CompiledHost, SBox)];
	}

	void SDskWorkspace::InspectCompiledAction()
	{
		if (!CompiledDetails)
		{
			FDetailsViewArgs Args;
			Args.bAllowSearch = true;
			Args.bUpdatesFromSelection = false;
			Args.bLockable = false;
			Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
			auto& PropertiesModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
			CompiledDetails = PropertiesModule.CreateStructureDetailView(Args, FStructureDetailsViewArgs(), TSharedPtr<FStructOnScope>());
			CompiledDetails->GetDetailsView()->SetIsPropertyEditingEnabledDelegate(
				FIsPropertyEditingEnabled::CreateLambda([] { return false; }));
			CompiledHost->SetContent(CompiledDetails->GetWidget().ToSharedRef());
		}

		// Recompilation can replace every action. Never let a details node alias the document's storage.
		TSharedPtr<FStructOnScope> Snapshot;
		if (const auto* Action = Document->Valid() ? Document->FindAction(Selected) : nullptr)
		{
			auto* Type = FDreamSkillAction::StaticStruct();
			Snapshot = MakeShared<FStructOnScope>(Type);
			Type->CopyScriptStruct(Snapshot->GetStructMemory(), Action);
		}
		CompiledDetails->SetStructureData(Snapshot);
	}
}
