// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class DreamSkillGASTests : ModuleRules
{
	public DreamSkillGASTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] {
			"Core", "CoreUObject", "Engine", "GameplayAbilities", "GameplayTags", "GameplayTasks",
			"DreamSkillCore", "DreamSkillRuntime", "DreamSkillGAS"
		});
		PrivateDependencyModuleNames.AddRange(new[] {
			"DreamSkillTests", "DreamSkillAnimation", "DreamSkillLang", "DreamSkillCompiler", "DreamSkillCombat", "DreamSkillPresentation",
			"DreamSkillRealm", "StateTreeModule", "NetCore", "PhysicsCore", "Niagara"
		});
		bool HasPlugin(string Name) => File.Exists(Path.Combine(PluginDirectory, "..", Name, Name + ".uplugin"));
		bool bRealm = HasPlugin("DreamRealm");
		bool bStage = HasPlugin("DreamStage");
		PrivateDefinitions.Add("DSK_WITH_REALM=" + (bRealm ? "1" : "0"));
		PrivateDefinitions.Add("DSK_WITH_STAGE=" + (bStage ? "1" : "0"));
		PrivateDefinitions.Add("DSK_WITH_TREE=" + (HasPlugin("DreamStateTree") ? "1" : "0"));
		if (bRealm) { PrivateDependencyModuleNames.AddRange(new[] { "DreamRealmRuntime", "DreamRealmActors", "DreamRealmRendering", "RenderCore", "RHI" }); }
		if (bStage) { PrivateDependencyModuleNames.AddRange(new[] { "DreamStageTypes", "DreamStage" }); }
		if (Target.bBuildEditor) { PrivateDependencyModuleNames.Add("UnrealEd"); }
	}
}
