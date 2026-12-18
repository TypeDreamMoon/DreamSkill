// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;

public class DreamSkillEditor : ModuleRules
{
	public DreamSkillEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] {
			"Core", "CoreUObject", "Engine", "InputCore", "Json", "Sockets", "Projects", "GameplayTags", "StateTreeModule", "Slate", "SlateCore",
			"UnrealEd", "ContentBrowser", "DesktopPlatform", "WorkspaceMenuStructure", "PropertyEditor", "AssetRegistry",
			"Niagara", "AnimationCore", "DreamSkillAnimation", "GameplayAbilities", "GameplayTasks", "DreamSkillGAS", "DreamSkillCore", "DreamSkillRuntime", "DreamSkillLang", "DreamSkillCompiler"
		});
	}
}
