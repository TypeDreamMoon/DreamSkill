// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Editor
{
	class FWorkspace;

	namespace Transfer
	{
		struct FBindings
		{
			FName State;
			TMap<FName, FSoftObjectPath> References;
		};

		FString Sidecar(const FString& SetPath);
		bool Read(const FString& SetPath, FBindings& Out, FString& Error);
		bool Write(const FString& SetPath, const FBindings& Data, FString& Error);
		/** Copy a validated source closure, including unsaved buffers, to a new child directory. */
		bool Export(const FWorkspace& Doc, const FString& Parent, FString& OutSetPath, FString& Error);
	}
}
