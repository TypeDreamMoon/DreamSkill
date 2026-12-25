// Copyright DreamMoon. All Rights Reserved.

#include "DskTestExamples.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"

FString UE::DreamSkill::Tests::ExampleRoot()
{
	const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
	if (!Plugin)
	{
		UE_LOG(LogTemp, Error, TEXT("DreamSkill is missing from the plugin registry."));
		return {};
	}
	return Plugin->GetBaseDir() / TEXT("Examples");
}
