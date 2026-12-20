// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;

public class DreamSkillTraining : ModuleRules
{
	public DreamSkillTraining(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "PhysicsCore", "Projects",
			"DreamSkillCore", "DreamSkillRuntime", "DreamSkillCombat" });
	}
}
