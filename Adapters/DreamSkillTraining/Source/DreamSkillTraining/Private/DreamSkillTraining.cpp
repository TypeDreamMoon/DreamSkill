// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillBackendRegistry.h"
#include "DreamSkillComponent.h"
#include "DreamSkillProjectBackend.h"
#include "Modules/ModuleManager.h"

#if !UE_BUILD_SHIPPING
#include "DreamSkillTrainingProbe.h"
#endif

class FDreamSkillTrainingModule final : public IModuleInterface
{
	FDreamSkillBackendRegistration Token;

public:
	void StartupModule() override
	{
		FString Error;
		Token = FDreamSkillBackendRegistry::Register(TEXT("TrainingProject"),
			[](UDreamSkillComponent& Host, const UDreamSkillSet& Set, FString&) -> UDreamSkillBackend*
			{
				FDreamSkillProjectHooks Hooks;
				Hooks.Validate = [](const FDreamSkillRequest& In) -> FName
				{
					const auto* Action = In.Action();
					if (In.Slot != TEXT("Strike") || !Action || Action->HitEvents.IsEmpty() ||
						!In.Definition->Cost.IsEmpty() || !Action->Cost.IsEmpty() || In.Definition->CooldownMs != 0)
					{
						return TEXT("UnsupportedTrainingAction");
					}
					return NAME_None;
				};
				Hooks.Commit = [](const FDreamSkillRequest&) -> FName { return NAME_None; };
				Hooks.End = [](const FDreamSkillActionHandle&, bool) {};
				return UDreamSkillProjectBackend::Create(Host, Set.Backend, MoveTemp(Hooks));
			}, Error);
		if (!Token.IsValid()) { UE_LOG(LogTemp, Error, TEXT("TrainingProject: %s"), *Error); return; }
#if !UE_BUILD_SHIPPING
		UE::DreamSkill::Training::EnableProbe();
#endif
	}

	void ShutdownModule() override
	{
#if !UE_BUILD_SHIPPING
		UE::DreamSkill::Training::DisableProbe();
#endif
		if (Token.IsValid()) { ensure(FDreamSkillBackendRegistry::Unregister(Token)); }
	}
};

IMPLEMENT_MODULE(FDreamSkillTrainingModule, DreamSkillTraining)
