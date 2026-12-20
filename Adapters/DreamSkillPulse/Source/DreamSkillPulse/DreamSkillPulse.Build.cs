// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;

public class DreamSkillPulse : ModuleRules
{
	public DreamSkillPulse(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "Projects", "DreamSkillCore", "DreamSkillRuntime" });
	}
}
