// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillTrackRegistry.h"
#include "DreamSkillBackendRegistry.h"
#include "DreamSkillProjectBackend.h"
#include "DreamSkillComponent.h"
#include "Components/PointLightComponent.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#if !UE_BUILD_SHIPPING
#include "DreamSkillPulseProbe.h"
#endif

namespace UE::DreamSkill::Pulse
{
	static double Level(const FDreamSkillTrack& Track, int32 Ms)
	{
		const double Phase = double(Ms - Track.StartMs) / (Track.EndMs - Track.StartMs);
		return FMath::Square(FMath::Sin(Phase * UE_DOUBLE_PI * Track.Params.FindChecked(TEXT("Count")).Number));
	}

	static UDreamSkillBackend* MakeProject(UDreamSkillComponent& Host, const UDreamSkillSet& Set, FString&)
	{
		// Deliberately small project policy. Every new cast spends one of two charges.
		auto Charges = MakeShared<int32>(2);
		FDreamSkillProjectHooks Hooks;
		Hooks.Validate = [Charges](const FDreamSkillRequest& In) -> FName
		{
			if (In.Slot != TEXT("Strike") || !In.Definition->Cost.IsEmpty() ||
				!In.Action()->Cost.IsEmpty() || In.Definition->CooldownMs) { return TEXT("UnsupportedPolicy"); }
			return In.bInternal || *Charges > 0 ? NAME_None : FName(TEXT("NoCharges"));
		};
		Hooks.Commit = [Charges](const FDreamSkillRequest& In) -> FName
		{
			if (In.bInternal) { return NAME_None; }
			if (*Charges <= 0) { return TEXT("NoCharges"); }
			--*Charges;
			return NAME_None;
		};
		Hooks.End = [](const FDreamSkillActionHandle&, bool) {};
		return UDreamSkillProjectBackend::Create(Host, Set.Backend, MoveTemp(Hooks));
	}
}

class FDreamSkillPulseModule final : public IModuleInterface
{
	using FContext = FDreamSkillTrackContext;
	FGuid Track;
	FDreamSkillBackendRegistration Backend;
	TMap<TPair<FGuid, FName>, TWeakObjectPtr<UPointLightComponent>> Lights;

public:
	void StartupModule() override
	{
		using namespace UE::DreamSkill::Pulse;
		FString Error;
		Backend = FDreamSkillBackendRegistry::Register(TEXT("PulseProject"), MakeProject, Error);
		if (!Backend.IsValid()) { UE_LOG(LogTemp, Error, TEXT("PulseProject: %s"), *Error); return; }
		FDreamSkillTrackSchema Schema;
		Schema.Type = TEXT("Pulse");
		Schema.Label = TEXT("光脉冲");
		Schema.bPreview = true;
		auto& R = Schema.Fields.AddDefaulted_GetRef();
		R.Name = TEXT("Radius");
		R.Label = TEXT("半径");
		R.Type = EDreamSkillTrackFieldType::Centimeters;
		R.bRanged = R.bRequired = true;
		R.Min = 1.;
		R.Max = 5000.;
		auto& C = Schema.Fields.AddDefaulted_GetRef();
		C.Name = TEXT("Count");
		C.Label = TEXT("脉冲次数");
		C.Type = EDreamSkillTrackFieldType::Integer;
		C.DefaultValue = TEXT("3");
		C.bRanged = true;
		C.Min = 1;
		C.Max = 32;
		FDreamSkillTrackCallbacks Callbacks;
		Callbacks.OnBegin = [this](const FContext& In)
		{
#if !UE_BUILD_SHIPPING
			UE::DreamSkill::Pulse::Observe(TEXT("Begin"), In);
#endif
			auto* Actor = In.Owner.Get();
			if (!IsValid(Actor) || !Actor->GetWorld() || !FApp::CanEverRender() || Actor->GetNetMode() == NM_DedicatedServer) { return; }
			auto* Light = NewObject<UPointLightComponent>(Actor, NAME_None, RF_Transient);
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetCastShadows(false);
			Light->SetAttenuationRadius(float(In.Track.Params.FindChecked(TEXT("Radius")).Number));
			Light->SetLightColor(FLinearColor(.18f, .68f, 1.f));
			Light->SetIntensity(0.f);
			if (auto* Root = Actor->GetRootComponent()) { Light->SetupAttachment(Root); }
			Light->RegisterComponent();
			Lights.Add({In.ExecutionId, In.Track.Id}, Light);
		};
		Callbacks.OnSample = [this](const FContext& In)
		{
#if !UE_BUILD_SHIPPING
			UE::DreamSkill::Pulse::Observe(TEXT("Sample"), In);
#endif
			if (auto* Light = Lights.FindRef({In.ExecutionId, In.Track.Id}).Get())
			{
				Light->SetIntensity(float(800. * Level(In.Track, In.TimeMs)));
			}
		};
		Callbacks.OnEnd = [this](const FContext& In)
		{
#if !UE_BUILD_SHIPPING
			UE::DreamSkill::Pulse::Observe(TEXT("End"), In);
#endif
			TWeakObjectPtr<UPointLightComponent> Light;
			if (Lights.RemoveAndCopyValue({In.ExecutionId, In.Track.Id}, Light) && Light.IsValid()) { Light->DestroyComponent(); }
		};
		Callbacks.OnPreview = [](const FDreamSkillTrack& Clip, int32 Ms)
		{
			return FString::Printf(TEXT("Pulse  %d ms   %.1f cm   %.0f%%"), Ms, Clip.Params.FindChecked(TEXT("Radius")).Number,
				100. * Level(Clip, Ms));
		};
		Track = FDreamSkillTrackRegistry::Register(Schema, MoveTemp(Callbacks), Error);
		if (!Track.IsValid())
		{
			FDreamSkillBackendRegistry::Unregister(Backend);
			Backend = {};
			UE_LOG(LogTemp, Error, TEXT("Pulse: %s"), *Error);
			return;
		}
#if !UE_BUILD_SHIPPING
		UE::DreamSkill::Pulse::EnableProbe();
#endif
	}

	void ShutdownModule() override
	{
#if !UE_BUILD_SHIPPING
		UE::DreamSkill::Pulse::DisableProbe();
#endif
		if (Track.IsValid()) { FDreamSkillTrackRegistry::Unregister(Track); }
		if (Backend.IsValid()) { FDreamSkillBackendRegistry::Unregister(Backend); }
	}
};

IMPLEMENT_MODULE(FDreamSkillPulseModule, DreamSkillPulse)
