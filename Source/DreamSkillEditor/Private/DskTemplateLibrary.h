// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillAnimationTypes.h"
#include "DreamSkillDefinition.h"

namespace UE::DreamSkill::Editor::Templates
{
	struct FTemplate
	{
		FString Id, Title, Category, Description, SetId, SkillId, Manifest;
		TArray<FString> Tags, Requires, Missing;
		bool bProject = false;

		bool Matches(const FString& Query) const;
	};

	struct FOptions
	{
		FString ParentFolder, SetId, SkillId;
	};

	struct FPreview
	{
		FString SetPath;
		FName State;
		TMap<FString, FString> Sources; // Flat filenames relative to the new set folder.
		TArray<FString> Bindings;
		FDreamSkillAction Action;
		FDreamSkillAnimPlanData Plan;
	};

	/** Scan Resources/Templates and the project's DreamSource/SkillTemplates (or a custom template root). */
	void Discover(TArray<FTemplate>& Out, TArray<FString>& Errors, const FString& ProjectRoot = FString());

	/** Game thread. Compile only reachable template files in memory. Neither operation overwrites an existing set. */
	bool Preview(const FTemplate& Item, const FOptions& Options, FPreview& Out, FString& Error);
	bool Create(const FTemplate& Item, const FOptions& Options, FPreview& Out, FString& Error, const FPreview* Reviewed = nullptr);
}
