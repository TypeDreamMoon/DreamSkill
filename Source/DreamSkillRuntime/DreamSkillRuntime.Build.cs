// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;

public class DreamSkillRuntime : ModuleRules
{
	public DreamSkillRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DreamSkillCore", "GameplayTags", "StateTreeModule", "GameplayStateTreeModule" });
	}
}
