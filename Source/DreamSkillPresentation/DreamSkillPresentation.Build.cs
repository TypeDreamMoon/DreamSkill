// Copyright DreamMoon. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class DreamSkillPresentation : ModuleRules
{
	public DreamSkillPresentation(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DreamSkillCore", "DreamSkillRuntime", "GameplayTags" });
		PrivateDependencyModuleNames.AddRange(new[] { "Niagara", "DreamSkillRealm", "DreamSkillShaders", "RHI", "RenderCore", "Renderer" });
		bool bStage = File.Exists(Path.Combine(PluginDirectory, "..", "DreamStage", "DreamStage.uplugin"));
		PrivateDefinitions.Add("DSK_WITH_STAGE=" + (bStage ? "1" : "0"));
		if (bStage) { PrivateDependencyModuleNames.AddRange(new[] { "DreamStage", "DreamStageTypes" }); }
	}
}
