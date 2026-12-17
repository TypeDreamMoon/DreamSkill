// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;

public class DreamSkillCore : ModuleRules
{
	public DreamSkillCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "GameplayTags" });
	}
}
