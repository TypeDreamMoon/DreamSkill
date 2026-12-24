// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskProfile.h"

namespace UE::DreamSkill::Editor
{
	/** Portable, editor-only soft references. No pose, actor, gameplay or machine-local state. */
	struct FDskPreviewProfile : Compiler::FResolvedProfile
	{
		/** Exact text of each ancestor at load time, used for save conflict checks and transfers. */
		TMap<FString, FString> Ancestors;
		FString BaseFile() const { return Dependencies.Num() > 1 ? Dependencies[1] : FString(); }
		void Detach() { Dependencies.Reset(); Ancestors.Reset(); }

		static bool FromBase(const FString& Entry, const FString& Parent, FDskPreviewProfile& Out, FString& Error);

		static FString Path(const FString& Entry);
		/** Missing sidecars are normal. A non-empty revision is the validated previous file text. */
		static bool Read(const FString& Entry, FDskPreviewProfile& Out, FString& Revision, FString& Error);
		bool Write(const FString& Entry, FString& Revision, FString& Error) const;
		bool CreateShared(const FString& Entry, const FString& Id, FString& Error) const;
	};
}
