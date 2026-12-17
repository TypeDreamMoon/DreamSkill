// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillAnimResolver.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Misc/AutomationTest.h"

#if DSK_WITH_DANIM
#include "DreamAnimSet.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::AnimResolver
{
	struct FFixture
	{
		USkeleton* Skeleton = NewObject<USkeleton>();
		USkeletalMeshComponent* Mesh = NewObject<USkeletalMeshComponent>();
		UAnimInstance* Anim = NewObject<UAnimInstance>(Mesh);
		UAnimSequence* Sequence = NewObject<UAnimSequence>();
		UAnimMontage* Montage = NewObject<UAnimMontage>();
		TMap<FString, UAnimationAsset*> Assets;
		FString Error;

		FFixture()
		{
			Anim->CurrentSkeleton = Skeleton;
			Sequence->SetSkeleton(Skeleton);
			Montage->SetSkeleton(Skeleton);
			Assets.Add(TEXT("AS_FocusFace"), Sequence);
			Assets.Add(TEXT("Sword.dam"), Montage);
			// A direct key with the same spelling must never bypass the AnimSet contract.
			Assets.Add(TEXT("AnimSet.Attack"), Montage);
		}

		UAnimationAsset* Resolve(const FString& Source, UObject* Set = nullptr, FName Group = TEXT("AB_Rin"))
		{
			return FDreamSkillAnimResolver::Resolve(Source, Anim, Group, Set, Assets, Error);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskExplicitAnimationLookup, "DreamSkill.Animation.Resolver.Explicit",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskExplicitAnimationLookup::RunTest(const FString& Parameters)
	{
		FFixture F;
		TestTrue(TEXT("missing binding reports source"), !F.Resolve(TEXT("AS_Unknown")) && F.Error.Contains(TEXT("AS_Unknown")));
		TestTrue(TEXT("sequence and cleared diagnostic"), F.Resolve(TEXT("AS_FocusFace")) == F.Sequence && F.Error.IsEmpty());
		TestTrue(TEXT("generated montage by decoded path"), F.Resolve(TEXT("Sword.dam")) == F.Montage);
		F.Assets.Add(TEXT("Sword.dam"), F.Sequence);
		TestNull(TEXT("a .dam result must be a montage"), F.Resolve(TEXT("Sword.dam")));
		F.Assets.Add(TEXT("Blend"), NewObject<UBlendSpace>());
		TestNull(TEXT("unsupported animation class"), F.Resolve(TEXT("Blend")));
		F.Assets.Add(TEXT("NoSkeleton"), NewObject<UAnimSequence>());
		TestNull(TEXT("missing asset skeleton"), F.Resolve(TEXT("NoSkeleton")));
		F.Anim->CurrentSkeleton = NewObject<USkeleton>();
		TestNull(TEXT("different playback skeleton"), F.Resolve(TEXT("AS_FocusFace")));
		TestTrue(TEXT("source asset left intact"), F.Sequence->GetSkeleton() == F.Skeleton);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskAnimSetLookup, "DreamSkill.Animation.Resolver.AnimSet",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskAnimSetLookup::RunTest(const FString& Parameters)
	{
		FFixture F;
		const FString Source(TEXT("AnimSet.Attack"));
		TestTrue(TEXT("no explicit fallback for AnimSet slots"), !F.Resolve(Source) && !F.Error.IsEmpty());
#if DSK_WITH_DANIM
		const FName Group(TEXT("AB_Rin"));
		const FName Other(TEXT("AB_Guardian"));
		const FName Slot(TEXT("Attack"));
		UDreamAnimSet* Set = NewObject<UDreamAnimSet>();
		Set->Skeleton = F.Skeleton;
		TestNull(TEXT("wrong set class"), F.Resolve(Source, F.Skeleton));
		TestNull(TEXT("no Blueprint group"), F.Resolve(Source, Set));
		Set->SyncSlots(Group, {{Slot, TEXT("AnimSequence")}});
		Set->SyncSlots(Other, {{Slot, TEXT("AnimMontage")}});
		TestNull(TEXT("unfilled slot"), F.Resolve(Source, Set));
		TestTrue(TEXT("fill sequence"), Set->SetAsset(Group, Slot, F.Sequence));
		TestTrue(TEXT("fill montage"), Set->SetAsset(Other, Slot, F.Montage));
		TestTrue(TEXT("unbound instance uses explicit set"), F.Resolve(Source, Set) == F.Sequence);
		TestTrue(TEXT("second group has independent asset"), F.Resolve(Source, Set, Other) == F.Montage);
		TestNull(TEXT("missing group does not borrow a slot"), F.Resolve(Source, Set, TEXT("AB_Missing")));
		TestNull(TEXT("missing slot"), F.Resolve(TEXT("AnimSet.Missing"), Set));
		TestNull(TEXT("nested slot path rejected"), F.Resolve(TEXT("AnimSet.A.Attack"), Set));

		Set->SyncSlots(Group, {});
		TestTrue(TEXT("DreamAnim retains the orphan asset"), Set->Find(Group, Slot) == F.Sequence);
		TestNull(TEXT("retained orphan cannot drive a skill"), F.Resolve(Source, Set));
		Set->SyncSlots(Group, {{Slot, TEXT("AnimMontage")}});
		TestNull(TEXT("old sequence cannot fill a retyped montage slot"), F.Resolve(Source, Set));
		Set->SyncSlots(Group, {{Slot, TEXT("AnimSequenceBase")}});
		TestTrue(TEXT("base declaration accepts a sequence"), F.Resolve(Source, Set) == F.Sequence);
		Set->Skeleton = NewObject<USkeleton>();
		TestNull(TEXT("set skeleton must match asset"), F.Resolve(Source, Set));
		Set->Skeleton = F.Skeleton;
		F.Anim->CurrentSkeleton = NewObject<USkeleton>();
		TestNull(TEXT("instance skeleton must match asset"), F.Resolve(Source, Set));
		TestTrue(TEXT("no lookup mutates the set"), Set->Find(Group, Slot) == F.Sequence && Set->Find(Other, Slot) == F.Montage);
#else
		TestTrue(TEXT("disabled feature explicitly diagnosed"), F.Error.Contains(TEXT("unavailable")));
#endif
		return true;
	}
}
#endif
