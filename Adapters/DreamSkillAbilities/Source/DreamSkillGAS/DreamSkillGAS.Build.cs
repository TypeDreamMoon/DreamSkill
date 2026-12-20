// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;

public class DreamSkillGAS : ModuleRules
{
	public DreamSkillGAS(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("DreamSkillAnimation");
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DreamSkillCore", "GameplayTags", "DreamSkillRuntime", "GameplayAbilities", "GameplayTasks" });
	}
}
