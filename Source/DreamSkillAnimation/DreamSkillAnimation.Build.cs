// Copyright DreamMoon. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class DreamSkillAnimation : ModuleRules
{
	public DreamSkillAnimation(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "GameplayTags",
			"GameplayAbilities", "GameplayTasks", "DreamSkillCore", "DreamSkillRuntime" });
		PrivateDependencyModuleNames.Add("DreamSkillGAS");
		bool bAnim = File.Exists(Path.Combine(PluginDirectory, "..", "DreamAnim", "DreamAnim.uplugin"));
		PrivateDefinitions.Add("DSK_WITH_DANIM=" + (bAnim ? "1" : "0"));
		if (bAnim) { PrivateDependencyModuleNames.Add("DreamAnim"); }
	}
}
