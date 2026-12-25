// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class DreamSkillTests : ModuleRules
{
	public DreamSkillTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "DreamSkillSandbox", "Json", "RHI", "RenderCore", "Projects" });
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DreamSkillCore", "DreamSkillLang", "DreamSkillCompiler", "GameplayTags", "AssetRegistry", "DreamSkillRuntime", "StateTreeModule" });
		PrivateDependencyModuleNames.AddRange(new[] { "DreamSkillAnimation", "DreamSkillCombat", "NetCore", "PhysicsCore", "MotionWarping" });
		PrivateDependencyModuleNames.AddRange(new[] { "DreamSkillPresentation", "Niagara", "AudioExtensions" });
		bool bRealm = File.Exists(Path.Combine(PluginDirectory, "..", "DreamRealm", "DreamRealm.uplugin"));
		PrivateDefinitions.Add("DSK_WITH_REALM=" + (bRealm ? "1" : "0"));
		PrivateDependencyModuleNames.Add("DreamSkillRealm");
		if (bRealm) { PrivateDependencyModuleNames.AddRange(new[] { "DreamRealmRuntime", "DreamRealmActors", "DreamRealmRendering", "RenderCore", "RHI" }); }
		bool bStage = File.Exists(Path.Combine(PluginDirectory, "..", "DreamStage", "DreamStage.uplugin"));
		PrivateDefinitions.Add("DSK_WITH_STAGE=" + (bStage ? "1" : "0"));
		if (bStage) { PrivateDependencyModuleNames.AddRange(new[] { "DreamStageTypes", "DreamStage" }); }
		bool bAnim = File.Exists(Path.Combine(PluginDirectory, "..", "DreamAnim", "DreamAnim.uplugin"));
		PrivateDefinitions.Add("DSK_WITH_DANIM=" + (bAnim ? "1" : "0"));
		if (bAnim) { PrivateDependencyModuleNames.Add("DreamAnim"); }
		bool bTree = File.Exists(Path.Combine(PluginDirectory, "..", "DreamStateTree", "DreamStateTree.uplugin"));
		PrivateDefinitions.Add("DSK_WITH_TREE=" + (bTree ? "1" : "0"));
		if (Target.bBuildEditor) { PrivateDependencyModuleNames.AddRange(new[] { "UnrealEd", "BlueprintGraph", "KismetCompiler", "Kismet" }); }
	}
}
