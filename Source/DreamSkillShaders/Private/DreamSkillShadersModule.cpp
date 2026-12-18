// Copyright DreamMoon. All Rights Reserved.

#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"

class FDreamSkillShadersModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		if (const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill")))
		{
			const auto Root = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Shaders"));
			if (FPaths::DirectoryExists(Root)) { AddShaderSourceDirectoryMapping(TEXT("/Plugin/DreamSkill"), Root); }
		}
	}
};

IMPLEMENT_MODULE(FDreamSkillShadersModule, DreamSkillShaders)
