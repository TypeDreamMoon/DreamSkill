// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillEffects.h"
#include "UObject/StrongObjectPtr.h"

class UPoseableMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;

// Only the local realm proxy is writable. Keep displaced dynamic instances alive for restoration.
class FDreamSkillMaterialFX
{
public:
	~FDreamSkillMaterialFX();
	void Apply(UPoseableMeshComponent* Mesh, const TArray<FDreamSkillEffect>& Clips, int32 Ms,
		const TMap<FName, TObjectPtr<UObject>>& Assets);
	void Stop();
	int32 Num() const { return Slots.Num(); }

private:
	struct FSlot
	{
		int32 Index = INDEX_NONE;
		TStrongObjectPtr<UMaterialInterface> Original;
		TWeakObjectPtr<UMaterialInstanceDynamic> Owned;
	};
	TWeakObjectPtr<UPoseableMeshComponent> Target;
	TWeakObjectPtr<UMaterialInterface> Replacement;
	TArray<FSlot> Slots;
	TArray<FName> Keys;
};
