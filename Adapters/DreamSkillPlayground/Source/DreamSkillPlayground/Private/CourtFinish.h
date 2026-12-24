// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;
class USceneComponent;
class USkinnedMeshComponent;
class UStaticMeshComponent;

namespace UE::GlassCourt
{
	/** Inputs for geometry and local material instances only. No fighter or world simulation required. */
	struct FCourtFinish
	{
		UMaterialInterface* Glow;
		UMaterialInterface* Matte;
		bool bRegent;
		bool bLance;
	};

	void BuildArmor(const FCourtFinish& Finish, USkinnedMeshComponent& Body, TArray<USceneComponent*>* PreviewParts = nullptr);
	void BuildWeapon(const FCourtFinish& Finish, UStaticMeshComponent& Grip, TArray<USceneComponent*>* PreviewParts = nullptr);
}
