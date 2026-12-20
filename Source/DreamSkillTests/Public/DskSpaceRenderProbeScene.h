// Copyright DreamMoon. All Rights Reserved.

#pragma once

#if DSK_WITH_REALM && DSK_WITH_STAGE
#include "CoreMinimal.h"
#include "Misc/PackageName.h"
#include "UObject/StrongObjectPtr.h"

class UAnimSequence;
class USkeletalMesh;
class USkeletalMeshComponent;
class UStaticMeshComponent;
class UMaterialInterface;
class UStaticMesh;

namespace UE::DreamSkill::Tests::RealmProbe
{
	inline const FVector Ground(0, 0, 1000);

	struct DREAMSKILLTESTS_API FScenery
	{
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		TStrongObjectPtr<UStaticMesh> Cube, Tower, Sphere, Cone;
		TStrongObjectPtr<UMaterialInterface> Stone, Light;
		TStrongObjectPtr<USkeletalMesh> Manny;
		TStrongObjectPtr<UAnimSequence> Idle, Attack;
		TWeakObjectPtr<USkeletalMeshComponent> Body;
		TWeakObjectPtr<UStaticMeshComponent> Weapon;
		TWeakObjectPtr<UAnimSequence> Playing;

		~FScenery();
		bool Load(FString& Error);
		AActor* Build(UWorld& World, bool bRealm) const;
		bool Dress(AActor& Fighter, FString& Error);
		void Pose(int32 TimeMs);
	};
}
#endif
