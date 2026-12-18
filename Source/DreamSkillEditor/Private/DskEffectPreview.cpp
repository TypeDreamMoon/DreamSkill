// Copyright DreamMoon. All Rights Reserved.

#include "DskEffectPreview.h"
#include "DreamSkillDefinition.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/Parse.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstanceController.h"
#include "PreviewScene.h"

namespace UE::DreamSkill::Editor
{
	namespace EffectPreview
	{
		constexpr int32 MaxSystems = 8;
		constexpr int32 MaxAgeMs = 10000;

		FName ParseSpawn(const FDreamSkillClip& Clip, FName& Role)
		{
			if (Clip.Track != TEXT("vfx") || Clip.Verb != TEXT("spawn")) { return NAME_None; }
			const TCHAR* Cursor = *Clip.Arguments;
			FString Token;
			if (!FParse::Token(Cursor, Token, false) || Token.Len() >= NAME_SIZE) { return NAME_None; }
			const FName Name(*Token);
			while (FParse::Token(Cursor, Token, false))
			{
				if (Token == TEXT("persist")) { continue; }
				if (Token != TEXT("at") || !FParse::Token(Cursor, Token, false) || Token.Len() >= NAME_SIZE) { return NAME_None; }
				Role = FName(*Token);
			}
			return Name;
		}

		FName SocketFor(const USkinnedMeshComponent& Body, const FDreamSkillAction& Action, FName Role)
		{
			if (!Body.GetSkinnedAsset() || Role.IsNone()) { return NAME_None; }
			if (const FName* Alias = Action.Roles.Find(Role))
			{
				FString Value = Alias->ToString();
				if (Value.RemoveFromStart(TEXT("Socket(Self,")) && Value.RemoveFromEnd(TEXT(")")))
				{
					Role = FName(*Value.TrimStartAndEnd());
				}
				else { Role = *Alias; }
			}
			if (Body.DoesSocketExist(Role)) { return Role; }
			// The example set's equipped weapon is external. Use the mannequin's grip when available.
			if (Role == TEXT("Weapon") || Role == TEXT("EquippedWeapon") || Role == TEXT("Weapon_R"))
			{
				if (Body.DoesSocketExist(TEXT("Weapon_R"))) { return TEXT("Weapon_R"); }
				if (Body.DoesSocketExist(TEXT("hand_r"))) { return TEXT("hand_r"); }
			}
			return NAME_None;
		}
	}

	FName FDskEffectPreview::Resource(const FDreamSkillClip& Clip)
	{
		FName Role;
		return EffectPreview::ParseSpawn(Clip, Role);
	}

	void FDskEffectPreview::Bind(FName ResourceName, UNiagaraSystem* System)
	{
		if (ResourceName.IsNone() || Find(ResourceName) == System) { return; }
		Reset();
		if (IsValid(System)) { Bindings.Add(ResourceName, TStrongObjectPtr<UNiagaraSystem>(System)); }
		else { Bindings.Remove(ResourceName); }
	}

	UNiagaraSystem* FDskEffectPreview::Find(FName ResourceName) const
	{
		const auto* Found = Bindings.Find(ResourceName);
		return Found && IsValid(Found->Get()) ? Found->Get() : nullptr;
	}

	void FDskEffectPreview::Reset()
	{
		for (auto& Pair : Instances)
		{
			if (IsValid(Pair.Value.Component.Get())) { Pair.Value.Component->DestroyComponent(); }
		}
		Instances.Reset();
		Current = NAME_None;
	}

	void FDskEffectPreview::ClearBindings()
	{
		Reset();
		Bindings.Reset();
	}

	void FDskEffectPreview::Sample(FPreviewScene& Scene, USkinnedMeshComponent* Body, FName State,
		const FDreamSkillAction* Action, int32 AtMs)
	{
		using namespace EffectPreview;
		UWorld* World = Scene.GetWorld();
		if (!Action || !IsValid(World) || World->WorldType != EWorldType::EditorPreview ||
			!IsValid(Body) || Body->GetWorld() != World || Bindings.IsEmpty())
		{
			Reset();
			return;
		}
		if (Current != State) { Reset(); }
		Current = State;

		// DreamStage's stop releases all preceding VFX. Equal timestamps retain source order.
		int32 StopMs = INDEX_NONE;
		int32 StopIndex = INDEX_NONE;
		for (int32 I = 0; I < Action->Clips.Num(); ++I)
		{
			const auto& Clip = Action->Clips[I];
			if (Clip.Track == TEXT("vfx") && Clip.Verb == TEXT("stop") && Clip.StartMs <= AtMs && Clip.StartMs >= StopMs)
			{
				StopMs = Clip.StartMs;
				StopIndex = I;
			}
		}

		// Bound both the number of active systems and the amount of history reconstructed on jumps.
		struct FCue { int32 Index; UNiagaraSystem* System; FName Socket; };
		TArray<FCue, TInlineAllocator<MaxSystems + 1>> Cues;
		for (int32 I = 0; I < Action->Clips.Num(); ++I)
		{
			const auto& Clip = Action->Clips[I];
			if (Clip.StartMs < 0 || Clip.StartMs > AtMs || AtMs - Clip.StartMs > MaxAgeMs ||
				(Clip.EndMs != INDEX_NONE && AtMs >= Clip.EndMs) || Clip.StartMs < StopMs ||
				(Clip.StartMs == StopMs && I < StopIndex)) { continue; }
			FName Role;
			UNiagaraSystem* System = Find(ParseSpawn(Clip, Role));
			if (!System || System->GetWarmupTickCount() > 300 ||
				(System->HasFixedTickDelta() && !(System->GetFixedTickDeltaTime() >= 0.001f))) { continue; }
			int32 Slot = 0;
			while (Slot < Cues.Num() && Action->Clips[Cues[Slot].Index].StartMs > Clip.StartMs) { ++Slot; }
			if (Slot >= MaxSystems) { continue; }
			Cues.Insert(FCue{I, System, SocketFor(*Body, *Action, Role)}, Slot);
			if (Cues.Num() > MaxSystems) { Cues.Pop(); }
		}

		for (auto It = Instances.CreateIterator(); It; ++It)
		{
			const auto* Cue = Cues.FindByPredicate([&](const FCue& Item) { return Item.Index == It.Key(); });
			auto* FX = It.Value().Component.Get();
			if (!Cue || !IsValid(FX) || FX->GetAsset() != Cue->System || FX->GetAttachParent() != Body ||
				It.Value().Socket != Cue->Socket || It.Value().StartMs != Action->Clips[Cue->Index].StartMs)
			{
				if (IsValid(FX)) { FX->DestroyComponent(); }
				It.RemoveCurrent();
			}
		}

		for (const auto& Cue : Cues)
		{
			auto& Instance = Instances.FindOrAdd(Cue.Index);
			auto* FX = Instance.Component.Get();
			if (!FX)
			{
				FX = NewObject<UNiagaraComponent>(GetTransientPackage(), NAME_None, RF_Transient);
				Instance.Component.Reset(FX);
				Instance.StartMs = Action->Clips[Cue.Index].StartMs;
				Instance.Socket = Cue.Socket;
				FX->SetAutoActivate(false);
				FX->SetAutoDestroy(false);
				FX->SetAllowScalability(false);
				FX->SetForceSolo(true);
				FX->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
				FX->SetSeekDelta(1.f / 60.f);
				FX->SetLockDesiredAgeDeltaTimeToSeekDelta(false);
				FX->SetCanRenderWhileSeeking(true);
				FX->SetMaxSimTime(0.001f);
				FX->SetAsset(Cue.System);
				FX->SetupAttachment(Body, Cue.Socket);
				FX->RegisterComponentWithWorld(World);
				if (FApp::CanEverRender()) { FX->Activate(true); }
			}
			FX->UpdateComponentToWorld();
			const float Age = (AtMs - Instance.StartMs) * 0.001f;
			if (Age != FX->GetDesiredAge())
			{
				// Completed bursts do not service Niagara's normal backwards seek.
				if (Age < FX->GetDesiredAge() && FX->IsComplete() && FApp::CanEverRender()) { FX->Activate(true); }
				FX->SetDesiredAge(Age);
				Instance.bPending = true;
			}
		}
		Tick();
	}

	bool FDskEffectPreview::Tick()
	{
		if (!FApp::CanEverRender()) { return false; }
		bool bChanged = false;
		for (auto& Pair : Instances)
		{
			auto& Instance = Pair.Value;
			auto* FX = Instance.Component.Get();
			if (!Instance.bPending || !IsValid(FX) || !FX->IsRegistered() || !IsValid(FX->GetAsset())) { continue; }
			// Tick only the solo component. Its normal tick also polls deferred activation after compilation.
			FX->TickComponent(0.f, LEVELTICK_ViewportsOnly, nullptr);
			FX->SetComponentTickEnabled(false);
			const auto Controller = FX->GetSystemInstanceController();
			if (!Controller || !Controller->IsValid()) { continue; }
			const auto* System = FX->GetAsset();
			const float Tolerance = System->HasFixedTickDelta() ? System->GetFixedTickDeltaTime() : UE_KINDA_SMALL_NUMBER;
			Instance.bPending = !FX->IsComplete() && FX->GetDesiredAge() - Controller->GetAge() >= Tolerance;
			bChanged = true;
		}
		return bChanged;
	}
}
