// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;

public class DreamSkillCompiler : ModuleRules
{
	public DreamSkillCompiler(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DreamSkillLang", "DreamSkillCore" });
	}
}
