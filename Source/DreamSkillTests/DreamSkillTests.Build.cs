// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class DreamSkillTests : ModuleRules
{
	public DreamSkillTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DreamSkillCore", "DreamSkillLang", "DreamSkillCompiler", "GameplayTags", "AssetRegistry", "DreamSkillRuntime", "DreamSkillGAS", "GameplayAbilities", "GameplayTasks", "StateTreeModule" });
		bool bTree = File.Exists(Path.Combine(PluginDirectory, "..", "DreamStateTree", "DreamStateTree.uplugin"));
		PrivateDefinitions.Add("DSK_WITH_TREE=" + (bTree ? "1" : "0"));
		if (Target.bBuildEditor) { PrivateDependencyModuleNames.Add("UnrealEd"); }
	}
}
