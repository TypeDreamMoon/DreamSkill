// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillDefinition.h"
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

	struct FCompiledSet
	{
		FName SetId, Character, Backend, Tree;
		int32 FrameRate = 60;
		int32 InputBufferMs = 180;
		TMap<FName, FName> Inputs, Channels, Roles;
		FName AnimBlueprint, AnimSet;
		TMap<FName, FString> ChannelSettings, InputGroups;
		TMap<FName, FDreamSkillDefinition> Slots;
		TArray<FDreamSkillRoute> Routes;
		FString Fingerprint, SourceFile;
		TArray<FString> Dependencies, DeferredBindings;
		TMap<FName, TSharedPtr<FDnaStageData>> Stages;
	};

	DREAMSKILLCOMPILER_API bool AttachStages(const FCompiledSet& Set, UDreamSkillSet& Asset, TArray<FIssue>& Issues);

	DREAMSKILLCOMPILER_API bool Fail(TArray<FIssue>& Issues, const Lang::FDocument& Doc,
		const Lang::FNode& Node, const TCHAR* Code, FString Message);

	/** Compile one set. Replace Out only after all its sources and links pass. */
	DREAMSKILLCOMPILER_API bool CompileSet(const FString& SetFile, FCompiledSet& Out, TArray<FIssue>& Issues);
}
