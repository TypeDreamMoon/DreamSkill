// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class FPreviewScene;
class UNiagaraComponent;
class UNiagaraSystem;
class USkinnedMeshComponent;
struct FDreamSkillAction;
struct FDreamSkillClip;

namespace UE::DreamSkill::Editor
{
	/** Owns transient solo systems in one non-ticking editor preview world. */
	class FDskEffectPreview final
	{
	public:
		FDskEffectPreview() = default;
		~FDskEffectPreview() { Reset(); }
		FDskEffectPreview(const FDskEffectPreview&) = delete;
		FDskEffectPreview& operator=(const FDskEffectPreview&) = delete;

		static FName Resource(const FDreamSkillClip& Clip);
		void Bind(FName ResourceName, UNiagaraSystem* System);
		UNiagaraSystem* Find(FName ResourceName) const;
		void ClearBindings();
		void Reset();

		/** Call after updating the pose. No pointer to the compiled draft is retained. */
		void Sample(FPreviewScene& Scene, USkinnedMeshComponent* Body, FName State, const FDreamSkillAction* Action, int32 AtMs);
		/** Retry pending activation or finish a budgeted seek. Never advances the playhead. */
		bool Tick();
		int32 NumActive() const { return Instances.Num(); }

	private:
		friend class FDskEffectPreviewTest;
		struct FInstance
		{
			TStrongObjectPtr<UNiagaraComponent> Component;
			FName Socket;
			int32 StartMs = 0;
			bool bPending = true;
		};

		FName Current;
		TMap<FName, TStrongObjectPtr<UNiagaraSystem>> Bindings;
		TMap<int32, FInstance> Instances;
	};
}
