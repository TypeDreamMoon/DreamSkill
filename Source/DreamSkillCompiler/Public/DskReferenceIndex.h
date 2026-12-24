// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Compiler
{
	/** Locations always refer to the original root-relative text. Line and column are one-based. */
	struct FReferenceSite
	{
		FString File;
		int32 Line = 1;
		int32 Column = 1;
		int32 Length = 1;
	};

	struct FSourceReference
	{
		FString Kind;
		FString Symbol;
		FReferenceSite Definition;
		FReferenceSite Use;
		/** Skill set context for a resolved binding. Static declarations have no set. */
		FString Set;
		bool bDefinition = false;
	};

	/** Immutable after construction. Build on a private instance using a complete text snapshot.
	 * No disk reads. Malformed documents are left to compiler diagnostics. External and unresolved
	 * uses have no Definition.File. This index is for navigation, not automatic source rewriting. */
	struct DREAMSKILLCOMPILER_API FReferenceIndex
	{
		TArray<FSourceReference> References;
		void Build(const FString& Root, const TMap<FString, FString>& Files);

		/** Includes the entry itself. Query paths may be absolute or relative to Root. */
		TArray<FString> AffectedSets(const FString& File) const;

		/** Match by symbol, category or path. With a source position, follow both the declaration
		 * and its resolved uses. If a shared line has multiple targets they are returned separately. */
		TArray<FSourceReference> Find(const FString& Query, const FString& File = {}, int32 Line = 0, int32 Column = 0) const;

	private:
		void AddCompanions(const TMap<FString, FString>& Files, const TMap<FString, FReferenceSite>& Roots);
		FString SourceRoot;
		TMap<FString, TSet<FString>> Impacts;
		FString Relative(const FString& File) const;
	};
}
