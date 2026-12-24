// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"

class UDreamSkillSet;
class USceneComponent;
class USkinnedMeshComponent;
class UStaticMeshComponent;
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
		/** Optional presentation-only parts. Return freshly registered transient children of Body or Grip.
		 * The viewport owns cleanup. Neither input is a gameplay actor or a project asset. */
		virtual bool SupportsOutfit(FName SetId) const { return false; }
		virtual FName Opponent(FName SetId) const { return NAME_None; }
		virtual void BuildOutfit(FName SetId, USkinnedMeshComponent& Body, UStaticMeshComponent* Grip,
			TArray<USceneComponent*>& Parts) {}
		virtual void SampleOutfit(USkinnedMeshComponent& Body, int32 AtMs, bool bFinisher) {}
	};

	/** One lifetime per viewport mannequin. The registered preview parents retain their attached children. */
	class DREAMSKILLEDITOR_API FSceneOutfit
	{
	public:
		FSceneOutfit() = default;
		~FSceneOutfit();
		FSceneOutfit(const FSceneOutfit&) = delete;
		FSceneOutfit& operator=(const FSceneOutfit&) = delete;
		void Sample(FName SetId, USkinnedMeshComponent* Body, UStaticMeshComponent* Grip, int32 AtMs, bool bFinisher);
		void Reset();
		int32 Num() const { return Children.Num(); }
	private:
		FName Set;
		TWeakObjectPtr<USkinnedMeshComponent> Model;
		TWeakObjectPtr<UStaticMeshComponent> Prop;
		TWeakObjectPtr<UObject> Skin, Weapon;
		TArray<TWeakObjectPtr<USceneComponent>> Children;
		bool bReplaced = false, bMainPass = true, bDepthPass = false;
	};

	DREAMSKILLEDITOR_API FName OutfitOpponent(FName SetId);
	DREAMSKILLEDITOR_API bool SupportsScenePreview(FName SetId, FName State);
	DREAMSKILLEDITOR_API bool LaunchScenePreview(const Compiler::FCompiledSet& Draft, FName State, FString& Message);
}
