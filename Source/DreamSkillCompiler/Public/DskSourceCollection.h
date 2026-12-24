// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCompiler.h"

namespace UE::DreamSkill::Compiler
{
	/** A single read-only snapshot. Keys are always paths relative to Root with forward slashes.
	 * An overlay can replace an existing source but cannot create or hide an on-disk file. */
	struct DREAMSKILLCOMPILER_API FSourceCollection
	{
		FString Root;
		TMap<FString, FString> Files;
		TSet<FString> Drafts;
		TArray<FIssue> Issues;

		static bool IsSource(const FString& File);
		bool Scan(const FString& Directory, const TMap<FString, FString>& AbsoluteDrafts = {});
		bool Read(const FString& Absolute, FString& Text) const;
		FString Relative(const FString& Absolute) const;
		TArray<FString> OrderedFiles() const;
	};
}
