// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;

public class DreamSkillShaders : ModuleRules
{
	public DreamSkillShaders(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "RHI", "RenderCore", "Renderer" });
		PrivateDependencyModuleNames.Add("Projects");
	}
}
