// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Editor
{
	class FWorkspace;

	namespace Wizard
	{
		struct FOptions
		{
			// A new set lives under ParentFolder/SetId. Append always uses the open document.
			FString ParentFolder;
			FString SetId = TEXT("MyCombat");
			FString SkillId = TEXT("Strike");
			FString DisplayName;
			int32 DurationMs = 600;
			int32 RadiusCm = 25;
			bool bLayered = true;
		};

		bool Create(const FWorkspace& Workspace, bool bAddToCurrent, const FOptions& Options,
			FString& OutSetPath, FName& OutState, FString& Error);
	}

	bool ShowSkillWizard(const FWorkspace& Workspace, bool bAddToCurrent, FString& OutSetPath, FName& OutState);
}
