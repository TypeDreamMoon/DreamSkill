// Copyright DreamMoon. All Rights Reserved.

using UnrealBuildTool;

public class DreamSkillPlayground : ModuleRules
{
	public DreamSkillPlayground(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "InputCore" });
		PrivateDependencyModuleNames.AddRange(new[] { "DreamSkillCore", "DreamSkillRuntime", "DreamSkillCombat",
			"DreamSkillAnimation", "DreamAnim", "MotionWarping", "DreamSkillPresentation", "ProceduralMeshComponent", "AudioExtensions", "RHI", "RenderCore", "Json" });
		if (Target.Type == TargetType.Editor)
		{
			PrivateDependencyModuleNames.AddRange(new[] { "DreamSkillEditor", "DreamSkillRealm", "UnrealEd",
				"DreamSkillCompiler", "DreamSkillLang", "Niagara", "Slate", "SlateCore" });
		}
	}
}
