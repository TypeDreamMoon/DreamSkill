// Copyright DreamMoon. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "DskParticleProfile.h"
#include "DreamSkillEffectProfile.h"
#include "DreamSkillProfiler.h"
#include "Misc/App.h"
#include "NiagaraComponent.h"
#include "NiagaraGPUProfilerInterface.h"
#include "NiagaraSystem.h"

namespace UE::DreamSkill::Particles
{
	using namespace Profiling;

#if !UE_BUILD_SHIPPING
	static uint64 Recording = 0;
	static TMap<TWeakObjectPtr<USceneComponent>, FName> Owners;
#endif

	void Observe(UNiagaraComponent* Component)
	{
#if !UE_BUILD_SHIPPING
		if (!Recording || !IsValid(Component) || !IsValid(Component->GetAsset())) { return; }
		const TWeakObjectPtr<USceneComponent> Key(Component);
		if (const FName* Name = Owners.Find(Key))
		{
			FEffectProfile::Observe(Recording, *Name);
			return;
		}
		if (Owners.Num() >= FRecorder::MaxHotspots)
		{
			for (auto It = Owners.CreateIterator(); It; ++It)
			{
				if (!It.Key().IsValid()) { It.RemoveCurrent(); }
			}
		}
		const FName System(*Component->GetAsset()->GetPathName());
		if (FEffectProfile::Observe(Recording, System) && Owners.Num() < FRecorder::MaxHotspots) { Owners.Add(Key, System); }
#endif
	}

	void Release(UNiagaraComponent* Component)
	{
#if !UE_BUILD_SHIPPING
		if (Recording) { Owners.Remove(TWeakObjectPtr<USceneComponent>(Component)); }
#endif
	}
}

class FDreamSkillPresentationModule final : public IModuleInterface
{
#if !UE_BUILD_SHIPPING
	FDelegateHandle Changed;
#if WITH_NIAGARA_GPU_PROFILER
	TUniquePtr<FNiagaraGpuProfilerListener> Listener;
#endif

	void SetRecording(uint64 Id)
	{
		using namespace UE::DreamSkill;
		Particles::Recording = Id;
		Particles::Owners.Reset();
#if WITH_NIAGARA_GPU_PROFILER
		Listener.Reset();
		if (Id && FApp::CanEverRender())
		{
			Listener = MakeUnique<FNiagaraGpuProfilerListener>();
			Listener->SetHandler([Id](const FNiagaraGpuFrameResultsPtr& Results)
			{
				if (!Results || Id != Profiling::FRecorder::Recording()) { return; }
				for (const auto& Packet : Results->DispatchResults)
				{
					// Ignore unrelated worlds, anonymous data-interface work, and returned pool leases.
					if (const FName* System = Particles::Owners.Find(Packet.OwnerComponent))
					{
						Profiling::FEffectProfile::Dispatch(Id, *System, Packet.DurationMicroseconds);
					}
				}
			});
			Listener->SetEnabled(true);
		}
#endif
	}

	virtual void StartupModule() override
	{
		using namespace UE::DreamSkill::Profiling;
		Changed = FEffectProfile::OnChanged().AddRaw(this, &FDreamSkillPresentationModule::SetRecording);
		SetRecording(FRecorder::Recording());
	}

	virtual void ShutdownModule() override
	{
		UE::DreamSkill::Profiling::FEffectProfile::OnChanged().Remove(Changed);
		SetRecording(0);
	}
#endif
};

IMPLEMENT_MODULE(FDreamSkillPresentationModule, DreamSkillPresentation)
