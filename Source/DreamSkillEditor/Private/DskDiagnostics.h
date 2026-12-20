// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPath.h"

namespace UE::DreamSkill::Editor
{
	class FWorkspace;

	namespace Audit
	{
		enum class EGroup : uint8 { All, Source, File, Backend, Stage, Track, Preview, Project };
		enum class ELevel : uint8 { Error, Warning, Binding, Ready };

		struct FLocation
		{
			FString File;
			int32 Line = 1, Column = 1;
		};

		struct FRow
		{
			EGroup Group;
			ELevel Level;
			FString Title, Advice;
			FLocation Site;
			FName State;
			int32 TimeMs = 0;
			// Only a confirmed, reversible declaration repair carries a precondition.
			FGuid Session;
			FString Original;
		};

		struct FBindings
		{
			TMap<FName, TWeakObjectPtr<UObject>> Live;
			TMap<FName, FSoftObjectPath> References;
			TFunction<bool(UObject*, FString&)> Compatible;
		};

		/** Observe the open closure and registries without loading assets or invoking runtime handlers. */
		TArray<FRow> Inspect(const FWorkspace& Doc, const FBindings& Bindings = {});
		bool Repair(FWorkspace& Doc, const FRow& Row, FString& Error);
	}
}
