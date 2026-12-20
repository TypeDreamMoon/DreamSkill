// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class AActor;
class UMaterialInterface;
class UStaticMesh;
class UWorld;

namespace UE::DreamSkill::Sandbox
{
	enum class EMap : uint8;

	struct FScenerySet
	{
		TStrongObjectPtr<UStaticMesh> Sphere, Blade;
		TStrongObjectPtr<UMaterialInterface> Glow;
		TWeakObjectPtr<AActor> Stage;

		bool Build(UWorld& World, EMap Map, bool bOcean, FString& Error);
		UMaterialInterface* Neon(UObject* Owner, FLinearColor Tint) const;
	};
}
