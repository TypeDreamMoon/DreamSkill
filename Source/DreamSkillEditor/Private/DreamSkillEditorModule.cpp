// Copyright DreamMoon. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "SDskWorkspace.h"
#include "MCP/DreamSkillMCP.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

class FDreamSkillEditorModule final : public IModuleInterface
{
	const FName TabId = TEXT("DreamSkillWorkspace");
public:
	virtual void StartupModule() override
	{
		if (!FSlateApplication::IsInitialized() || IsRunningCommandlet()) { return; }
		UE::DreamSkill::Editor::MCP::Startup();
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabId, FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
		{
			const auto Panel = SNew(UE::DreamSkill::Editor::SDskWorkspace);
			return SNew(SDockTab).TabRole(ETabRole::NomadTab)
				.OnCanCloseTab(SDockTab::FCanCloseTab::CreateSP(Panel, &UE::DreamSkill::Editor::SDskWorkspace::ConfirmDiscard))[Panel];
		}))
		.SetDisplayName(NSLOCTEXT("DreamSkill", "Workspace", "DreamSkill Workspace"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory());
	}

	virtual void ShutdownModule() override
	{
		UE::DreamSkill::Editor::MCP::Shutdown();
		if (FSlateApplication::IsInitialized()) { FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabId); }
	}
};

IMPLEMENT_MODULE(FDreamSkillEditorModule, DreamSkillEditor)
