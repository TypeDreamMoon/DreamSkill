// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillParser.h"

struct FDreamSkillTrackSchema;

namespace UE::DreamSkill::Editor
{
	class FWorkspace;

	/** Indices address a single immutable snapshot. A missing node is an optional insertion. */
	struct FSkillProperty
	{
		FString Key, Value, Hint;
		int32 Node = INDEX_NONE;
		bool bText = false;
		bool bDeclaration = false;
		bool bBuiltIn = false;
		bool bCanRemove = false;
	};

	struct FSkillPropertyGroup
	{
		FString Title, MissingGroup, ReadOnly;
		FName EffectId;
		int32 Owner = INDEX_NONE;
		TArray<int32> Fields;
		bool bExpanded = false;
	};

	class FSkillProperties
	{
	public:
		bool Open(const FWorkspace& Workspace, FName Selected, FString& Error);
		/** Restrict the sheet to one local Tracks block. NAME_None prepares a new declaration. */
		bool OpenTrack(const FWorkspace& Workspace, FName Selected, FName Id, const FDreamSkillTrackSchema& Schema, int32 AtMs, FString& Error);
		bool CreateTrack(FWorkspace& Workspace, const FString& Id, const FDreamSkillTrackSchema& Schema,
			const TMap<int32, FString>& Edits, FString& Error) const;
		bool Apply(FWorkspace& Workspace, const TMap<int32, FString>& Edits, FString& Error, const TSet<int32>& Removed = {}) const;
		const FString& File() const { return Source.FilePath; }
		const Lang::FSpan& Site(int32 Index) const { return Source.Nodes[Index].Span; }
		const Lang::FSpan* EffectSite(FName Id) const;
		const TArray<FSkillPropertyGroup>& Groups() const { return Sections; }
		const FSkillProperty& Field(int32 Index) const { return Fields[Index]; }

	private:
		bool CheckRevision(const FWorkspace& Workspace, FString& Error) const;
		Lang::FDocument Source;
		FString Folder, Fingerprint;
		FName State;
		TArray<FSkillPropertyGroup> Sections;
		TArray<FSkillProperty> Fields;
	};
}
