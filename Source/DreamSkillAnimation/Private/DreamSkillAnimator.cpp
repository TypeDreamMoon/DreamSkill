// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillAnimator.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "DreamSkillAnimPlan.h"
#include "DreamSkillAnimResolver.h"
#include "DreamSkillComponent.h"
#include "DreamSkillGASBackend.h"
#include "DreamSkillMontageBuilder.h"

namespace UE::DreamSkill::Animation
{
	struct FPrepared final : FDreamSkillPreparedAnimation
	{
		TWeakObjectPtr<UAnimInstance> Anim;
		FDreamSkillPlayback Playback;
	};
}

bool UDreamSkillAnimator::Bind(UDreamSkillComponent* Host, const UDreamSkillSet* Set, USkeletalMeshComponent* Mesh, FString& Error)
{
	Error.Reset();
	if (!IsValid(Host) || !IsValid(Set) || !IsValid(Mesh) || Mesh->GetOwner() != Host->GetOwner() ||
		!IsValid(Mesh->GetAnimInstance()) || !Host->BindAnimation(this, *Set))
	{
		Error = TEXT("Expected an idle equipped host, its skill set and a live animation instance on the same actor.");
		return false;
	}
	Target = Mesh;
	// Retain the channel contract independently of later publications of the editable set.
	OnRevision(*Set);
	return true;
}

void UDreamSkillAnimator::OnRevision(const UDreamSkillSet& Revision)
{
	const auto* Set = &Revision;
	Bindings = NewObject<UDreamSkillSet>(this);
	Bindings->Channels = Set->Channels;
	Bindings->ChannelSettings = Set->ChannelSettings;
	Bindings->AnimBlueprint = Set->AnimBlueprint;
	Bindings->AnimSet = Set->AnimSet;
}

FName UDreamSkillAnimator::Prepare(const FDreamSkillRequest& Request, TSharedPtr<FDreamSkillPreparedAnimation>& Out)
{
	Failure.Reset();
	Out.Reset();
	const FDreamSkillAction* Action = Request.Action();
	FDreamSkillAnimPlanData Plan;
	if (!Bindings || !Action || !FDreamSkillAnimPlan::Build(*Bindings, *Action, Plan, Failure)) { return TEXT("AnimationPlan"); }
	if (Plan.Layers.IsEmpty()) { return NAME_None; }

	UAnimInstance* Anim = Target.IsValid() ? Target->GetAnimInstance() : nullptr;
	if (!IsValid(Anim)) { Failure = TEXT("Animation instance unavailable."); return TEXT("AnimationInstance"); }
	auto Candidate = MakeShared<UE::DreamSkill::Animation::FPrepared>();
	Candidate->Anim = Anim;
	Candidate->Playback.DurationMs = Plan.DurationMs;
	TMap<FString, UAnimationAsset*> Resources;
	for (const auto& Pair : Assets) { Resources.Add(Pair.Key, Pair.Value.Get()); }
	for (const auto& Layer : Plan.Layers)
	{
		if (!Layer.Mask.IsNone() && GraphMasks.FindRef(Layer.Channel) != Layer.Mask)
		{
			Failure = FString::Printf(TEXT("Channel %s requires graph mask %s."), *Layer.Channel.ToString(), *Layer.Mask.ToString());
			return TEXT("AnimationMask");
		}
		UAnimationAsset* Source = FDreamSkillAnimResolver::Resolve(Layer.Source, Anim, Bindings->AnimBlueprint, ExplicitSet, Resources, Failure);
		if (!Source) { return TEXT("AnimationAsset"); }
		FDreamSkillBoundLayer Bound;
		if (!FDreamSkillMontageBuilder::Build(Layer, Source, Anim->CurrentSkeleton.Get(), Bound, Failure)) { return TEXT("AnimationBinding"); }
		// Two different slot names can still resolve to the same native group.
		for (const auto& Other : Candidate->Playback.Layers)
		{
			if (Other.Layer.Group == Bound.Layer.Group && Other.Layer.EndMs > Bound.Layer.StartMs)
			{
				Failure = TEXT("Overlapping native montage group: ") + Bound.Layer.Group.ToString();
				return TEXT("AnimationGroup");
			}
		}
		Candidate->Playback.Layers.Add(MoveTemp(Bound));
	}
	Out = MoveTemp(Candidate);
	return NAME_None;
}

bool UDreamSkillAnimator::Play(const FDreamSkillRequest& Request, const FDreamSkillPreparedAnimation& Prepared, UDreamSkillBackend& Backend)
{
	const auto& Ready = static_cast<const UE::DreamSkill::Animation::FPrepared&>(Prepared);
	UAnimInstance* Anim = Ready.Anim.Get();
	if (!Anim || !Target.IsValid() || Target->GetAnimInstance() != Anim)
	{
		Failure = TEXT("Animation instance changed during activation.");
		return false;
	}
	UAbilitySystemComponent* ASC = nullptr;
	UGameplayAbility* Ability = nullptr;
	if (auto* GAS = Cast<UDreamSkillGASBackend>(&Backend))
	{
		ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Target->GetOwner());
		const auto* Spec = ASC ? ASC->FindAbilitySpecFromHandle(GAS->FindSpec(Request.Slot)) : nullptr;
		if (!Spec || !Spec->IsActive() || !(Ability = Spec->GetPrimaryInstance()))
		{
			Failure = TEXT("The committed gameplay ability is no longer active.");
			return false;
		}
	}
	if (!Player.Start(Anim, ASC, Ability, Request.Handle, Ready.Playback, Failure)) { return false; }
	ActiveInstance = Anim;
	Playing = Request.Handle;
	Live = Ready.Playback;
	return true;
}

const FDreamSkillPlayback* UDreamSkillAnimator::Playback(const FDreamSkillActionHandle& Handle) const
{
	return Playing.ExecutionId.IsValid() && Handle == Playing ? &Live : nullptr;
}

bool UDreamSkillAnimator::Sample(const FDreamSkillActionHandle& Handle, int32 FallbackMs, int32& LocalMs)
{
	if (Playing != Handle) { return false; }
	if (!Target.IsValid() || !ActiveInstance.IsValid() || Target->GetAnimInstance() != ActiveInstance.Get())
	{
		Failure = TEXT("The original animation graph is no longer attached to this mesh.");
		return false;
	}
	return Player.Update(Handle, FallbackMs, LocalMs, Failure);
}

void UDreamSkillAnimator::Stop(const FDreamSkillActionHandle& Handle)
{
	if (Handle != Playing) { return; }
	Player.Stop(Handle);
	ActiveInstance.Reset();
	Playing = {};
	Live = {};
}
