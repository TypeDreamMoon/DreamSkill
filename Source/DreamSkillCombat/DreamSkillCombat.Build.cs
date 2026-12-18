// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;

public class DreamSkillCombat : ModuleRules
{
	public DreamSkillCombat(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "GameplayTags",
			"PhysicsCore", "DreamSkillCore", "DreamSkillRuntime" });
		PrivateDependencyModuleNames.AddRange(new[] { "GameplayAbilities", "GameplayTasks", "MotionWarping" });
	}
}
