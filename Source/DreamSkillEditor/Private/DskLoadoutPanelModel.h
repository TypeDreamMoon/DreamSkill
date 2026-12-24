// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskLoadouts.h"

namespace UE::DreamSkill::Editor
{
	class FWorkspace;
}

namespace UE::DreamSkill::Editor::Armory
{
	enum class EGroup : uint8 { Character, Weapon, Loadout };

	struct FBinding
	{
		FString Slot, Skill;
	};

	struct FEntry
	{
		EGroup Group = EGroup::Character;
		FString Id, Base, Character, Tree;
		TArray<FString> Weapons;
		TArray<FBinding> Bindings;
	};

	/** Independent, same-directory working copy. No disk writes until a reviewed plan is confirmed. */
	struct FDraft
	{
		TArray<TSharedPtr<FEntry>> Entries;
		FString File;
		FGuid Session;
		bool bDirty = false;
		bool bReady = false;
		Compiler::FLoadoutPlan Plan;
		TMap<FString, FString> Differences;

		TSharedRef<FEntry> Add(EGroup Group, const FString& Suggestion = {});
		void Changed();
		bool Start(const FWorkspace& Doc, FString& Error);
		bool Load(const FWorkspace& Doc, const FString& Path, FString& Error);
		bool Preview(const FWorkspace& Doc, FString& Error);
		bool Commit(const FWorkspace& Doc, FString& Message);
		bool Current(const FWorkspace& Doc, FString& Error) const;
		FString Overview() const;

	private:
		bool Decode(const FString& Source, FString& Error);
		FString Encode() const;
		bool Unmodified() const;
		bool Matches(const FString& Path, const FString& Expected) const;
		FString Original, Reviewed;
		bool bExisting = false, bBom = false;
	};
}
