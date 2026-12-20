// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class ACharacter;
class UPoseableMeshComponent;
class UStaticMeshComponent;

namespace UE::DreamSkill::Sandbox
{
	/** Owns only the renderable replica. No gameplay components or cross-world attachment. */
	struct FShowProxy
	{
		TWeakObjectPtr<AActor> Actor;
		TWeakObjectPtr<UPoseableMeshComponent> Mesh;
		TWeakObjectPtr<UStaticMeshComponent> SourceWeapon, Weapon;

		bool Spawn(UWorld& World, ACharacter& Hero);
		bool Follow(ACharacter& Hero);
		void Stop();
	};
}
