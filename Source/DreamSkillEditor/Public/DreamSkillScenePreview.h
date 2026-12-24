// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"

class UDreamSkillSet;
namespace UE::DreamSkill::Compiler { struct FCompiledSet; }

namespace UE::DreamSkill::Editor
{
	/** Editor-only scene hosts opt in to specific sets. The base editor never loads a project module. */
	class IScenePreview : public IModularFeature
	{
	public:
		static FName FeatureName() { return TEXT("DreamSkill.ScenePreview"); }
		virtual bool Supports(FName SetId, FName State) const = 0;
		/** Draft is transient. The host must retain it across any asynchronous launch. */
		virtual bool Launch(UDreamSkillSet& Draft, FName State, FString& Message) = 0;
	};

	DREAMSKILLEDITOR_API bool SupportsScenePreview(FName SetId, FName State);
	DREAMSKILLEDITOR_API bool LaunchScenePreview(const Compiler::FCompiledSet& Draft, FName State, FString& Message);
}
