// Copyright DreamMoon. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class DreamSkillSandbox : ModuleRules
{
	public DreamSkillSandbox(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DreamSkillCore", "AudioExtensions" });
		PrivateDependencyModuleNames.AddRange(new[] {
			"Projects", "Json", "PhysicsCore", "Niagara", "InputCore", "Slate", "SlateCore", "RHI", "RenderCore",
			"GameplayAbilities", "GameplayTags", "GameplayTasks", "DreamSkillRuntime", "DreamSkillGAS",
			"DreamSkillCombat", "DreamSkillAnimation", "DreamSkillPresentation", "DreamSkillCompiler", "DreamSkillLang"
		});
		bool bRealm = File.Exists(Path.Combine(PluginDirectory, "..", "DreamRealm", "DreamRealm.uplugin"));
		PrivateDefinitions.Add("DSK_WITH_REALM=" + (bRealm ? "1" : "0"));
		if (bRealm) { PrivateDependencyModuleNames.Add("DreamRealmRuntime"); }
		bool bStage = File.Exists(Path.Combine(PluginDirectory, "..", "DreamStage", "DreamStage.uplugin"));
		PrivateDefinitions.Add("DSK_WITH_STAGE=" + (bStage ? "1" : "0"));
		if (bStage) { PrivateDependencyModuleNames.AddRange(new[] { "DreamStage", "DreamStageTypes" }); }
		if (Target.bBuildEditor) { PrivateDependencyModuleNames.Add("UnrealEd"); }
	}
}
