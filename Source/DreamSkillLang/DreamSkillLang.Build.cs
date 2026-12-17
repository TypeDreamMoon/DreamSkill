// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;

public class DreamSkillLang : ModuleRules
{
	public DreamSkillLang(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core" });
	}
}
