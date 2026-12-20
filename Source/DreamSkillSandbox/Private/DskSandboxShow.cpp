// Copyright DreamMoon. All Rights Reserved.

#include "DskSandboxShow.h"
#include "DskSandboxShowProxy.h"
#include "DskStarfallSound.h"
#include "DreamSkillAudioFX.h"
#include "DreamSkillCameraSampler.h"
#include "DreamSkillDefinition.h"
#include "DreamSkillEffectStatus.h"
#include "DreamSkillPresentationComponent.h"
#include "DreamSkillSandboxDirector.h"
#include "DreamSkillSandboxTypes.h"
#include "DreamSkillSpacePlayer.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "NiagaraSystem.h"
#include "RHIGlobals.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Sandbox
{
	// The pair has markers, but no authored Stage. Compose both bodies in a side-on shot.
	static void Execution(const FDreamSkillAction& Action, int32 Ms, const ACharacter& Hero,
		const ACharacter& Partner, FMinimalViewInfo& View, TArray<FDreamSkillEffect>& Selection)
	{
		const int32 Align = Action.Markers.FindRef(TEXT("Align"));
		const int32 Contact = Action.Markers.FindRef(TEXT("Contact"));
		const int32 Commit = Action.Markers.FindRef(TEXT("Commit"));
		const int32 Release = Action.Markers.FindRef(TEXT("Release"));
		if (Ms >= Release || Commit <= Contact || Release <= Commit) { return; }
		const float Enter = FMath::SmoothStep(0.f, float(FMath::Max(1, Align)), float(Ms));
		const float Exit = FMath::SmoothStep(float(FMath::Max(Commit, Release - 260)), float(Release), float(Ms));
		const float Push = FMath::SmoothStep(float(Contact), float(Commit), float(Ms));
		const FVector Axis = (Partner.GetActorLocation() - Hero.GetActorLocation()).GetSafeNormal2D();
		const FVector Side = FVector::CrossProduct(FVector::UpVector, Axis);
		const FVector Aim = FMath::Lerp(Hero.GetActorLocation(), Partner.GetActorLocation(), .5) + FVector(0, 0, 16 + 22 * Push);
		const FVector Eye = Aim + Side * (440 - 125 * Push) - Axis * (85 - 130 * Push) + FVector(0, 0, 42 - 60 * Push);
		const float Weight = Enter * (1.f - Exit);
		if (!Axis.IsNearlyZero())
		{
			View.Location = FMath::Lerp(View.Location, Eye, Weight);
			View.Rotation = FQuat::Slerp(View.Rotation.Quaternion(), (Aim - Eye).Rotation().Quaternion(), Weight).Rotator();
			View.FOV = FMath::Lerp(View.FOV, 52.f - 7.f * Push, Weight);
		}

		if (Ms < Commit) { return; }
		auto Cue = [&](FName Id, EDreamSkillEffectKind Kind, int32 Length, float Strength)
		{
			if (Ms >= Commit + Length) { return; }
			auto& E = Selection.AddDefaulted_GetRef();
			E.Id = Id;
			E.Kind = Kind;
			E.StartMs = Commit;
			E.EndMs = Commit + Length;
			E.FadeOutMs = Length;
			E.Strength = Strength;
			E.Color = FLinearColor(.72f, .86f, 1.f);
			if (Kind == EDreamSkillEffectKind::Light) { E.Socket = TEXT("hand_r"); E.Radius = 360.f; }
			if (Kind == EDreamSkillEffectKind::Sound) { E.Asset = TEXT("ImpactSFX"); }
		};
		Cue(TEXT("MoonHit"), EDreamSkillEffectKind::Screen, 96, .72f);
		Cue(TEXT("MoonEdge"), EDreamSkillEffectKind::Light, 256, 85.f);
		Cue(TEXT("MoonImpact"), EDreamSkillEffectKind::Sound, 600, .8f);
	}

	struct FShow::FImpl
	{
		TWeakObjectPtr<UWorld> Battle, Ocean;
		TStrongObjectPtr<UDreamSkillPresentationComponent> Bindings;
		TWeakObjectPtr<UDreamSkillSet> Set;
		TWeakObjectPtr<ACharacter> Hero;
		FDreamSkillSandboxDirector Main, Stage;
		FShowProxy Proxy;
		FDreamSkillAudioFX Audio;
		FDreamSkillMix Mix;
		FDreamSkillEffectStatus Stats;
		FName Slot, ActionId;
		bool bReady = false, bMainActive = false;

		void Load()
		{
			// Use an unregistered asset table for GC ownership, never the live game's viewer registry.
			Bindings.Reset(NewObject<UDreamSkillPresentationComponent>(GetTransientPackage(), NAME_None, RF_Transient));
			Starfall::BindSound(*Bindings.Get());
			if (!FApp::CanEverRender() || GUsingNullRHI || IsRunningDedicatedServer()) { return; }
			auto& Assets = Bindings->Assets;
			auto* Mantle = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/DreamSkill48/M_StarMantle.M_StarMantle"), nullptr, LOAD_NoWarn | LOAD_Quiet);
			// Inspect usage without asking Unreal to modify/recompile a user's material.
			if (Mantle && Mantle->GetUsageByFlag(MATUSAGE_SkeletalMesh)) { Assets.Add(TEXT("StarMantle"), Mantle); }
			auto* Stars = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/DreamSkill48/NS_StarBurst.NS_StarBurst"), nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (!Stars)
			{
				Stars = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Systems/RadialBurst.RadialBurst"), nullptr, LOAD_NoWarn | LOAD_Quiet);
			}
			if (Stars) { Assets.Add(TEXT("StarBurst"), Stars); }
			auto* Trail = LoadObject<UNiagaraSystem>(nullptr,
				TEXT("/Niagara/DefaultAssets/Templates/Systems/AttributeReaderTrails.AttributeReaderTrails"), nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (Trail) { Assets.Add(TEXT("BladeTrail"), Trail); }
		}

		void Leave()
		{
			Stage.Stop();
			Proxy.Stop();
			bReady = false;
		}

		void Stop()
		{
			Audio.Stop();
			Main.Stop();
			bMainActive = false;
			Leave();
			Hero.Reset();
			Set.Reset();
			Slot = ActionId = NAME_None;
			Stats = {};
		}

		void Start(UDreamSkillSet& ActiveSet, const FDreamSkillAction& Action, FName InSlot, ACharacter& Actor, ACharacter* Target)
		{
			Stop();
			Set = &ActiveSet;
			Hero = &Actor;
			Slot = InSlot;
			ActionId = Action.Id;
			const FName Key(*(Slot.ToString() + TEXT(".") + Action.Id.ToString()));
			auto* Asset = ActiveSet.Stages.FindRef(Key).Get();
			TMap<FName, TWeakObjectPtr<AActor>> Roles;
			Roles.Add(TEXT("Hero"), &Actor);
			Roles.Add(TEXT("Self"), &Actor);
			Roles.Add(TEXT("Target"), Target);
			for (const auto& Role : Action.Roles)
			{
				if (Role.Value == TEXT("Self")) { Roles.Add(Role.Key, &Actor); }
				else if (Role.Value == TEXT("Target")) { Roles.Add(Role.Key, Target); }
			}
			if (Asset) { Main.Start(&Actor, Asset, Roles); }
			if (Action.Space.bEnabled && Action.Space.Scene == TEXT("StarOcean") && Ocean.IsValid() && Proxy.Spawn(*Ocean.Get(), Actor))
			{
				Roles.Reset();
				Roles.Add(TEXT("Self"), Proxy.Actor);
				Roles.Add(Action.Space.Role, Proxy.Actor);
				bReady = Action.CameraRig.bEnabled || (Asset && Stage.Start(Proxy.Actor.Get(), Asset, Roles));
				if (!bReady) { Leave(); }
			}
		}

		void Sample(const FDreamSkillAction& Action, ACharacter& Actor, ACharacter* Target, int32 Ms,
			FMinimalViewInfo& View, UTextureRenderTarget2D* Output)
		{
			if (bReady && (Ms >= Action.Space.ReturnMs || !Ocean.IsValid() || !Proxy.Follow(Actor))) { Leave(); }
			auto Space = FDreamSkillSpacePlayer::Evaluate(Action.Space, EDreamSkillViewPolicy::Full, Ms, bReady, false);
			auto* Host = Space.bInside ? Proxy.Actor.Get() : &Actor;
			const FVector Feet = Actor.GetMesh()->GetComponentLocation() - Actor.GetActorLocation();
			if (Action.CameraRig.bEnabled)
			{
				const FTransform Anchor = Host->GetActorTransform();
				const FTransform Look = !Space.bInside && Target && Action.CameraRig.LookAt == TEXT("Target") ?
					Target->GetActorTransform() : Anchor;
				FDreamSkillCameraSampler::Sample(Action.CameraRig, Ms, Anchor, Action.CameraRig.LookAt.IsNone() ? nullptr : &Look, View);
			}
			else if (!Space.bInside || !Stage.Camera(Ms, FVector::ZeroVector, View))
			{
				if (Space.bInside)
				{
					Leave();
					Space = FDreamSkillSpacePlayer::Evaluate(Action.Space, EDreamSkillViewPolicy::World, Ms, false, false);
					Host = &Actor;
				}
				Main.Camera(Ms, Action.Space.bEnabled ? Feet : FVector::ZeroVector, View);
			}

			const auto Policy = Action.Space.bEnabled ? Space.LocalPolicy : EDreamSkillViewPolicy::Authored;
			const auto Grade = FDreamSkillViewer::Evaluate(Action.View, Policy, Ms);
			if (Grade.Exposure != 0.f)
			{
				auto& PP = View.PostProcessSettings;
				PP.bOverride_AutoExposureBias = true;
				PP.AutoExposureBias += Grade.Exposure;
				View.PostProcessBlendWeight = 1.f;
			}

			TArray<FDreamSkillEffect> Selection;
			for (const auto& E : Action.Effects)
			{
				if (Ms < E.StartMs || Ms >= E.EndMs) { continue; }
				if (E.Layer != EDreamSkillEffectLayer::Both && (E.Layer == EDreamSkillEffectLayer::Realm) != Space.bInside) { continue; }
				Selection.Add(E);
			}
			if (Action.Pair.bEnabled && Target) { Execution(Action, Ms, Actor, *Target, View, Selection); }

			Stats = {};
			Stats.TimeMs = Ms;
			Stats.bRealm = Space.bInside;
			Stats.bMuted = Mix.bMuted;
			if (Space.bInside)
			{
				// Clear the other world's capture effects without stopping its camera track.
				if (bMainActive) { Main.Capture(&Actor, nullptr, nullptr, {}, Ms, Bindings->Assets, View, Stats); bMainActive = false; }
				Stage.Capture(Host, Proxy.Mesh.Get(), Output, Selection, Ms, Bindings->Assets, View, Stats);
			}
			else
			{
				Main.Capture(Host, nullptr, Output, Selection, Ms, Bindings->Assets, View, Stats);
				bMainActive = true;
			}
			Audio.Preview(Selection, Ms, Bindings->Assets, Mix);
			Stats.Voices = Audio.Num();
		}
	};

	FShow::FShow() : Impl(MakeUnique<FImpl>()) {}
	FShow::~FShow() { Stop(); }

	bool FShow::Initialize(UGameInstance*, UWorld& Battle, UWorld* Ocean, FString& Error)
	{
		Stop();
		Impl->Battle.Reset();
		Impl->Ocean.Reset();
		if (Battle.bIsTearingDown || Ocean == &Battle)
		{
			Error = TEXT("Sandbox cameras require distinct, live worlds.");
			return false;
		}
		Impl->Battle = &Battle;
		Impl->Ocean = Ocean;
		if (!Impl->Bindings.IsValid()) { Impl->Load(); }
		return true;
	}

	void FShow::Sample(const FFrame& Frame, UDreamSkillSet* ActiveSet, FMinimalViewInfo& InOut, UTextureRenderTarget2D* Output)
	{
		if (Frame.bSkipped || Frame.Slot.IsNone() || Frame.Units.IsEmpty() || !IsValid(ActiveSet) || !Impl->Battle.IsValid())
		{
			Stop();
			return;
		}
		const auto& Unit = Frame.Units[0];
		auto* Actor = Unit.Body.Get();
		const auto* Skill = ActiveSet->FindSkill(Frame.Slot);
		const auto* Action = Skill ? Skill->FindAction(Unit.Action) : nullptr;
		if (!Actor || !IsValid(Actor->GetMesh()) || Actor->GetWorld() != Impl->Battle.Get() || !Action || Unit.ActionMs < 0 ||
			(Action->View.bEnabled && Unit.ActionMs >= Action->View.RecoverMs)) { Stop(); return; }
		const auto* Partner = Frame.Units.FindByPredicate([&](const FUnit& Other) { return Other.Id == Frame.Target; });
		auto* Target = Partner ? Partner->Body.Get() : nullptr;
		if (Target && Target->GetWorld() != Actor->GetWorld()) { Target = nullptr; }
		if (Impl->Set.Get() != ActiveSet || Impl->Slot != Frame.Slot || Impl->ActionId != Unit.Action ||
			Impl->Hero.Get() != Actor || Unit.ActionMs < Impl->Stats.TimeMs)
		{
			Impl->Start(*ActiveSet, *Action, Frame.Slot, *Actor, Target);
		}
		Impl->Sample(*Action, *Actor, Target, Unit.ActionMs, InOut, Output);
	}

	void FShow::SetMuted(bool bMuted)
	{
		Impl->Mix.bMuted = bMuted;
		if (bMuted) { Impl->Audio.Stop(); Impl->Stats.Voices = 0; }
	}

	bool FShow::InOcean() const { return Impl->Stats.bRealm; }
	void FShow::Stop() { Impl->Stop(); }

	FString FShow::Status() const
	{
		const auto& S = Impl->Stats;
		return FString::Printf(TEXT("%s  FX=%d Light=%d Mat=%d Screen=%d Audio=%d"),
			S.bRealm ? TEXT("星海") : TEXT("战场"), S.Particles, S.Lights, S.MaterialSlots, S.Screen, S.Voices);
	}
}
