// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;

public class DreamSkillTests : ModuleRules
{
	public DreamSkillTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DreamSkillCore", "DreamSkillLang", "DreamSkillCompiler", "GameplayTags", "AssetRegistry", "DreamSkillRuntime", "DreamSkillGAS", "GameplayAbilities", "GameplayTasks" });
		if (Target.bBuildEditor) { PrivateDependencyModuleNames.Add("UnrealEd"); }
	}
}
