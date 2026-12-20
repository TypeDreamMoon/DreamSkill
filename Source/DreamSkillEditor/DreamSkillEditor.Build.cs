// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class DreamSkillEditor : ModuleRules
{
	public DreamSkillEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("DreamSkillSandbox");
		PrivateDependencyModuleNames.AddRange(new[] {
			"Core", "CoreUObject", "Engine", "InputCore", "Json", "Sockets", "Projects", "GameplayTags", "StateTreeModule", "Slate", "SlateCore",
			"MovieScene", "MovieSceneTracks", "LevelSequence", "CinematicCamera",
			"UnrealEd", "ContentBrowser", "DesktopPlatform", "WorkspaceMenuStructure", "PropertyEditor", "AssetRegistry",
			"Niagara", "AnimationCore", "DreamSkillAnimation", "DreamSkillCombat", "DreamSkillPresentation", "GameplayAbilities", "GameplayTasks", "DreamSkillGAS", "DreamSkillCore", "DreamSkillRuntime", "DreamSkillLang", "DreamSkillCompiler"
		});
		bool bStage = File.Exists(Path.Combine(PluginDirectory, "..", "DreamStage", "DreamStage.uplugin"));
		PrivateDefinitions.Add("DSK_WITH_STAGE=" + (bStage ? "1" : "0"));
		if (bStage) { PrivateDependencyModuleNames.Add("DreamStageTypes"); }
	}
}
