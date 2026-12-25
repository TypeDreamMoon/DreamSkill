// Copyright DreamMoon. All Rights Reserved.

#include "Modules/ModuleManager.h"

#include "DreamSkillProfiler.h"

class FDreamSkillRuntimeModule final : public IModuleInterface
{
public:
	virtual void ShutdownModule() override
	{
		using namespace UE::DreamSkill::Profiling;
		FRecorder::End(FRecorder::Recording());
	}
};

IMPLEMENT_MODULE(FDreamSkillRuntimeModule, DreamSkillRuntime)
