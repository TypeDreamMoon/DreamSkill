// Copyright DreamMoon. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class DreamSkillRealm : ModuleRules
{
	public DreamSkillRealm(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
		bool bRealm = File.Exists(Path.Combine(PluginDirectory, "..", "DreamRealm", "DreamRealm.uplugin"));
		PrivateDefinitions.Add("DSK_WITH_REALM=" + (bRealm ? "1" : "0"));
		if (bRealm)
		{
			PrivateDependencyModuleNames.AddRange(new[] { "DreamRealmRuntime", "DreamRealmActors", "DreamRealmRendering" });
		}
	}
}
