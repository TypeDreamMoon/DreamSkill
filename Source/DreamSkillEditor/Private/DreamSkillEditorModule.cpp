// Copyright DreamMoon. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "SDskWorkspace.h"
#include "DskIcons.h"
#include "DskPairPose.h"
#include "DreamSkillSandboxPair.h"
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
		UE::DreamSkill::Editor::Icons::Register();
		UE::DreamSkill::Sandbox::TrainingPairBuilder().BindLambda([](const FDreamSkillAction& Action,
			USkeletalMesh* A, USkeletalMesh* B, UAnimSequence* Idle, UAnimSequence*& Cast, UAnimSequence*& Reaction)
		{
			using namespace UE::DreamSkill::Editor;
			const FDskPairSource Hero{A, Idle, FTransform(FRotator(0, -90, 0))};
			const FDskPairSource Other{B, Idle, FTransform(FRotator(0, 90, 0), FVector(Action.Pair.DistanceCm, 0, 0))};
			FDskPairBake Bake;
			FString Summary, Error;
			if (!BakePairPose(Action, Hero, Other, FString(), Summary, Error, &Bake)) { return false; }
			Cast = Bake.Initiator;
			Reaction = Bake.Receiver;
			return Cast && Reaction;
		});
		FTabManager::RegisterDefaultTabWindowSize(FTabId(TEXT("DreamSkill.Sandbox")), FVector2D(1440, 850));
		UE::DreamSkill::Editor::MCP::Startup();
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabId, FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
		{
			const auto Tab = SNew(SDockTab).TabRole(ETabRole::NomadTab);
			const auto Panel = SNew(UE::DreamSkill::Editor::SDskWorkspace).OwnerTab(Tab);
			Tab->SetCanCloseTab(SDockTab::FCanCloseTab::CreateSP(Panel, &UE::DreamSkill::Editor::SDskWorkspace::ConfirmDiscard));
			Tab->SetContent(Panel);
			return Tab;
		}))
		.SetDisplayName(NSLOCTEXT("DreamSkill", "Workspace", "DreamSkill Workspace"))
		.SetIcon(UE::DreamSkill::Editor::Icons::Get("DreamSkill"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory());
	}

	virtual void ShutdownModule() override
	{
		UE::DreamSkill::Sandbox::TrainingPairBuilder().Unbind();
		UE::DreamSkill::Editor::MCP::Shutdown();
		if (FSlateApplication::IsInitialized())
		{
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabId);
			FTabManager::UnregisterDefaultTabWindowSize(FTabId(TEXT("DreamSkill.Sandbox")));
		}
		UE::DreamSkill::Editor::Icons::Unregister();
	}
};

IMPLEMENT_MODULE(FDreamSkillEditorModule, DreamSkillEditor)
