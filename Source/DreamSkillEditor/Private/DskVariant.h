// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskWorkspace.h"

namespace UE::DreamSkill::Editor::Variants
{
	/** The edited block is materialized from the same expansion the game compiles. */
	struct FMember
	{
		FString Name, Label, Source, Value;
		Lang::ENodeKind Kind = Lang::ENodeKind::Field;
	};

	struct FCatalog
	{
		FName Slot, Action;
		FString Parent, BaseSet, Fingerprint;
		FGuid Session;
		TArray<FMember> Members;

		bool Inspect(const FWorkspace& Doc, FName State, FString& Error);
		bool Matches(const FWorkspace& Doc) const;
	};

	struct FRequest
	{
		FString SkillId, SetId;
		/** Complete inherited member by its original, case-sensitive declaration name. */
		TMap<FString, FString> Replacements;
		bool bInheritPreview = true;
	};

	class FPlan
	{
	public:
		bool Prepare(const FWorkspace& Doc, const FCatalog& Base, const FRequest& Options, FString& Error);
		bool Ready() const { return !Fingerprint.IsEmpty(); }
		const FString& SkillSource() const { return Skill; }
		const FString& SetSource() const { return Set; }
		const FString& PreviewSource() const { return Preview; }
		const FString& Review() const { return Summary; }
		bool Install(const FWorkspace& Doc, FString& Path, FString& Error) const;

	private:
		FGuid Session;
		FString BaseRevision, ProfileRevision, Skill, Set, Preview, SkillFile, SetFile, Fingerprint, Summary;
		TMap<FString, FString> Ancestors;
		bool bCheckProfile = false;

		bool CheckInputs(const FWorkspace& Doc, FString& Error) const;
	};
}
