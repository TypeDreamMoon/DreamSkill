// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCompiler.h"

class FJsonObject;

namespace UE::DreamSkill::Compiler
{
	/** For the manifest editor. Guards JSON shape, depth and duplicate keys before
	 * deserializing. Allows incomplete documents; PlanLoadoutsDraft checks semantics. */
	DREAMSKILLCOMPILER_API bool ParseLoadoutManifest(const FString& Source, TSharedPtr<FJsonObject>& Root, FString& Error);

	enum class ELoadoutStatus : uint8 { New, Update, Current, Conflict };

	struct DREAMSKILLCOMPILER_API FLoadoutOutput
	{
		/** Case-sensitive IDs. Tree is the optional .dtr override, including its extension. */
		FString Id, Character, Base, Tree;
		FString Path, Source, Fingerprint;
		TArray<FString> Weapons;
		TMap<FString, FString> Skills;
		/** Winning binding, e.g. Base.Ranger, Character.Hunter, Weapon.Bow, Override.Heavy. */
		TMap<FString, FString> SlotOrigins;
		ELoadoutStatus Status = ELoadoutStatus::Conflict;
	};

	struct DREAMSKILLCOMPILER_API FLoadoutPlan
	{
		FString Manifest;
		TArray<FLoadoutOutput> Outputs;
		/** Includes originals and dependencies, so a superseded preview cannot replace them. */
		FString Revision;
	};

	/** All callback and output paths are absolute. Returns false for any issue, including
	 * conflicts. Partial previews are for diagnostics only. Read must return false for a
	 * missing file. In-memory edits must first be saved before using WriteLoadouts. */
	DREAMSKILLCOMPILER_API bool PlanLoadoutsDraft(const FString& Manifest,
		TFunctionRef<bool(const FString&, FString&)> Read, FLoadoutPlan& Out, TArray<FIssue>& Issues);
	DREAMSKILLCOMPILER_API bool PlanLoadouts(const FString& Manifest, FLoadoutPlan& Out, TArray<FIssue>& Issues);

	/** Recompile the disk snapshot, stage every change, and roll back on install failure.
	 * Only verified generated outputs from this manifest can be replaced.
	 * On success, Issues may contain warnings about retained backups or retired sets. */
	DREAMSKILLCOMPILER_API bool WriteLoadouts(const FLoadoutPlan& Plan, TArray<FIssue>& Issues);
}
