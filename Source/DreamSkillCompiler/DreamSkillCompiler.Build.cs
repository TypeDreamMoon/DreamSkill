// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class DreamSkillCompiler : ModuleRules
{
	public DreamSkillCompiler(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DreamSkillLang", "DreamSkillCore", "GameplayTags" });
		PrivateDependencyModuleNames.AddRange(new[] { "AssetRegistry", "Json", "StateTreeModule", "DreamSkillRuntime" });
		bool bTree = File.Exists(Path.Combine(PluginDirectory, "..", "DreamStateTree", "DreamStateTree.uplugin"));
		PrivateDefinitions.Add("DSK_WITH_TREE=" + (bTree ? "1" : "0"));
		if (bTree)
		{
			PrivateDependencyModuleNames.AddRange(new[] { "DreamStateTreeCompiler", "DreamStateTreeLang" });
		}
		bool bStage = File.Exists(Path.Combine(PluginDirectory, "..", "DreamStage", "DreamStage.uplugin"));
		PrivateDefinitions.Add("DSK_WITH_STAGE=" + (bStage ? "1" : "0"));
		if (bStage)
		{
			PrivateDependencyModuleNames.AddRange(new[] { "DreamStageCompiler", "DreamStageTypes" });
		}
	}
}
