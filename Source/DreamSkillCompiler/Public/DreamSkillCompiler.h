// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillDefinition.h"
#include "DreamSkillRoles.h"
#include "DreamSkillParser.h"
#include "DreamSkillRoutes.h"

struct FDnaStageData;

namespace UE::DreamSkill::Compiler
{
	struct FIssue
	{
		FString File;
		Lang::FDiagnostic Diagnostic;
	};

	/** Editor-side mapping, never serialized into a gameplay object. Times precede clock resolution. */
	struct FClipSource
	{
		FString File, DefinitionFile, Start, End;
		Lang::FSpan Site, Definition;
	};

	/** Half-open spans in the unexpanded draft. Shared keys are navigation-only. */
	struct FCameraKeySource
	{
		FString File, DefinitionFile;
		Lang::FSpan Site, Definition;
		TMap<FName, Lang::FSpan> Values;
		bool bReadOnly = true;
	};

	struct FCompiledSet
	{
		FName SetId, Character, Backend, Tree;
		int32 FrameRate = 60;
		int32 InputBufferMs = 180;
		TMap<FName, FName> Inputs, Channels, Roles;
		TMap<FName, FDreamSkillRoleDeclaration> RoleDeclarations;
		FName AnimBlueprint, AnimSet;
		TMap<FName, FString> ChannelSettings, InputGroups;
		TMap<FName, FDreamSkillDefinition> Slots;
		TArray<FDreamSkillRoute> Routes;
		TMap<FGuid, FClipSource> ClipSources;
		TMap<FString, FCameraKeySource> CameraKeySources; // Slot.Action.Key
		FString Fingerprint, SourceFile;
		TArray<FString> Dependencies, DeferredBindings;
		TMap<FName, TSharedPtr<FDnaStageData>> Stages;
	};

	DREAMSKILLCOMPILER_API bool AttachStages(const FCompiledSet& Set, UDreamSkillSet& Asset, TArray<FIssue>& Issues);

	DREAMSKILLCOMPILER_API bool Fail(TArray<FIssue>& Issues, const Lang::FDocument& Doc,
		const Lang::FNode& Node, const TCHAR* Code, FString Message);

	/** Compile a working copy. Read is called once per reachable, validated absolute path. */
	DREAMSKILLCOMPILER_API bool CompileDraft(const FString& SetFile,
		TFunctionRef<bool(const FString&, FString&)> Read, FCompiledSet& Out, TArray<FIssue>& Issues);

	/** Compile one set. Replace Out only after all its sources and links pass. */
	DREAMSKILLCOMPILER_API bool CompileSet(const FString& SetFile, FCompiledSet& Out, TArray<FIssue>& Issues);
}
