// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;

public class DreamSkillEditor : ModuleRules
{
	public DreamSkillEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] {
			"Core", "CoreUObject", "Engine", "InputCore", "GameplayTags", "StateTreeModule", "Slate", "SlateCore",
			"UnrealEd", "DesktopPlatform", "WorkspaceMenuStructure", "PropertyEditor", "AssetRegistry",
			"DreamSkillCore", "DreamSkillRuntime", "DreamSkillLang", "DreamSkillCompiler"
		});
	}
}
