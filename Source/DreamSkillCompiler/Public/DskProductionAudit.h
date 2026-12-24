// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskSourceCollection.h"
#include "DskReferenceIndex.h"

namespace UE::DreamSkill::Compiler
{
	struct FAuditRow
	{
		FString File, Set, Character, Backend, Fingerprint;
		TArray<FString> Sources, Bindings;
		int32 Slots = 0, Actions = 0, Routes = 0, PassedCases = 0;
		bool bValid = false;
	};

	struct FAuditProblem
	{
		FString File, Code, Message, Entry;
		int32 Line = 1, Column = 1;
		bool bWarning = false;
	};

	/** Compiles the snapshot only. No assets, drafts or generated sets are written.
	 * Use asset checks only in the target project with its asset registry available. */
	struct DREAMSKILLCOMPILER_API FProductionAudit
	{
		TArray<FAuditRow> Entries;
		TArray<FAuditProblem> Problems;
		FReferenceIndex Index;
		TArray<FString> Manifests, Profiles, CaseFiles;
		int32 PassedCases = 0;
		bool bAssetsChecked = false;
		bool bCancelled = false;

		void Run(const FSourceCollection& Snapshot, bool bCheckAssets = false,
			TFunction<bool(const FString&)> Continue = {});
		int32 Errors() const;
		bool Passed() const { return !bCancelled && !Entries.IsEmpty() && Errors() == 0; }
		TArray<FString> AffectedSets(const FString& File) const;
		FString Report(const FSourceCollection& Snapshot, const FString& Query = {}, const FString& ImpactFile = {}, bool bStrict = false) const;
	};
}
