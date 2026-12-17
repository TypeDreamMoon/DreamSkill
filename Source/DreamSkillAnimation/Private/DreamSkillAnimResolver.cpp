// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillAnimResolver.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"

#if DSK_WITH_DANIM
#include "DreamAnimLibrary.h"
#include "DreamAnimSet.h"
#include "UObject/UnrealType.h"

namespace UE::DreamSkill::AnimResolver
{
	/** Do not apply the swap here. Only the animation update may change the graph's active set. */
	static UDreamAnimSet* SelectSet(UAnimInstance* Anim, UObject* ExplicitSet, FString& Error)
	{
		if (Anim)
		{
			const UClass* Class = Anim->GetClass();
			const FProperty* Active = Class->FindPropertyByName(UDreamAnimLibrary::ActiveSetVariable);
			const FProperty* Pending = Class->FindPropertyByName(UDreamAnimLibrary::PendingSetVariable);
			if (Active || Pending)
			{
				const FObjectPropertyBase* PendingObject = CastField<FObjectPropertyBase>(Pending);
				if (!Active || !PendingObject || !PendingObject->PropertyClass
					|| !PendingObject->PropertyClass->IsChildOf(UDreamAnimSet::StaticClass()))
				{
					Error = TEXT("Invalid DreamAnim set binding on the animation instance.");
					return nullptr;
				}
				if (PendingObject->GetObjectPropertyValue_InContainer(Anim))
				{
					Error = TEXT("DreamAnim set swap is pending. Retry after the animation update.");
					return nullptr;
				}
				UDreamAnimSet* Set = UDreamAnimLibrary::GetAnimSet(Anim);
				if (IsValid(Set)) return Set;
				Error = TEXT("The bound animation instance has no active DreamAnim set.");
				return nullptr;
			}
		}
		if (IsValid(ExplicitSet))
		{
			if (UDreamAnimSet* Set = Cast<UDreamAnimSet>(ExplicitSet)) return Set;
		}
		Error = TEXT("Expected a DreamAnim set for an unbound animation instance.");
		return nullptr;
	}

	static bool MatchesType(const UAnimationAsset& Asset, FName Type)
	{
		// Slot types are Unreal class names without the U prefix. Accept declared base types.
		for (const UClass* Class = Asset.GetClass(); Class; Class = Class->GetSuperClass())
		{
			if (Class->GetFName() == Type) return true;
			if (Class == UAnimationAsset::StaticClass()) break;
		}
		return false;
	}

	static UAnimationAsset* ResolveSlot(const UDreamAnimSet& Set, FName Blueprint, FName Slot, FString& Error)
	{
		const FDreamAnimSetGroup* Group = Set.Groups.FindByPredicate([Blueprint](const FDreamAnimSetGroup& Row)
		{
			return Row.Blueprint == Blueprint;
		});
		if (!Group)
		{
			Error = FString::Printf(TEXT("Missing DreamAnim Blueprint group '%s'."), *Blueprint.ToString());
			return nullptr;
		}
		const FDreamAnimSetSlot* Row = Group->Slots.FindByPredicate([Slot](const FDreamAnimSetSlot& Entry)
		{
			return Entry.Name == Slot;
		});
		if (!Row || Row->bOrphan)
		{
			Error = FString::Printf(TEXT("Missing or orphaned DreamAnim slot '%s.%s'."), *Blueprint.ToString(), *Slot.ToString());
			return nullptr;
		}

		// Read the graph's actual lookup. A stale slot may still hold a value after a type change.
		UAnimationAsset* Asset = Set.Find(Blueprint, Slot);
		if (!IsValid(Asset) || Asset != Row->Asset.Get() || !MatchesType(*Asset, Row->Type))
		{
			Error = FString::Printf(TEXT("DreamAnim slot '%s.%s' needs a valid '%s' asset."),
				*Blueprint.ToString(), *Slot.ToString(), *Row->Type.ToString());
			return nullptr;
		}
		if (!IsValid(Set.Skeleton.Get()) || Asset->GetSkeleton() != Set.Skeleton.Get())
		{
			Error = FString::Printf(TEXT("DreamAnim slot '%s.%s' does not match the set skeleton."), *Blueprint.ToString(), *Slot.ToString());
			return nullptr;
		}
		return Asset;
	}
}
#endif

UAnimationAsset* FDreamSkillAnimResolver::Resolve(const FString& Source, UAnimInstance* Anim, FName Blueprint,
	UObject* AnimSet, const TMap<FString, UAnimationAsset*>& Assets, FString& Error)
{
	Error.Reset();
	if (!IsInGameThread() || (Anim && !IsValid(Anim)))
	{
		Error = TEXT("Animation lookup needs a valid game-thread context.");
		return nullptr;
	}
	UAnimationAsset* Asset = nullptr;
	const bool bSlot = Source.StartsWith(TEXT("AnimSet."));
	if (bSlot)
	{
#if DSK_WITH_DANIM
		using namespace UE::DreamSkill::AnimResolver;
		const FString Slot = Source.Mid(UE_ARRAY_COUNT(TEXT("AnimSet.")) - 1);
		if (Blueprint.IsNone() || Slot.IsEmpty() || Slot.Len() >= NAME_SIZE || Slot.Contains(TEXT(".")) || FName(*Slot).IsNone())
		{
			Error = TEXT("Expected a Blueprint group and a single AnimSet slot name.");
			return nullptr;
		}
		const UDreamAnimSet* Set = SelectSet(Anim, AnimSet, Error);
		if (!Set) return nullptr;
		Asset = ResolveSlot(*Set, Blueprint, FName(*Slot), Error);
		if (!Asset) return nullptr;
#else
		Error = TEXT("DreamAnim support is unavailable for ") + Source;
		return nullptr;
#endif
	}
	else
	{
		Asset = Assets.FindRef(Source);
		if (Source.IsEmpty() || !IsValid(Asset))
		{
			Error = TEXT("Missing explicit animation asset: ") + Source;
			return nullptr;
		}
	}

	if (!Asset->IsA<UAnimMontage>() && ((!bSlot && Source.EndsWith(TEXT(".dam"))) || !Asset->IsA<UAnimSequence>()))
	{
		Error = TEXT("Expected a sequence or montage, with a generated montage required for .dam: ") + Source;
		return nullptr;
	}
	if (!IsValid(Asset->GetSkeleton()) || (Anim && Anim->CurrentSkeleton.Get() != Asset->GetSkeleton()))
	{
		Error = TEXT("Missing or mismatched animation skeleton: ") + Source;
		return nullptr;
	}
	return Asset;
}
