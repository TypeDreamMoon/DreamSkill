// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCompiler.h"

namespace UE::DreamSkill::Compiler::Assembly
{
	struct FInput
	{
		explicit FInput(TFunctionRef<bool(const FString&, FString&)> InRead) : ReadText(InRead) {}
		TFunctionRef<bool(const FString&, FString&)> ReadText;
		FString Root;
		TMap<FString, FString> Texts;
		TMap<FString, Lang::FDocument> Sources;
		TMap<FName, FString> Paths;
		TMap<FName, FString> Bindings;
		TMap<FName, FName> Groups;
		FString TreeFile;

		bool Read(const FString& File, const FString& Extension, FString& Path, TArray<FIssue>& Issues);
		bool Load(const FString& Path, TArray<FIssue>& Issues, int32 Depth = 0);
		bool ReadSet(const Lang::FDocument& Set, FCompiledSet& Out, TArray<FIssue>& Issues);
		FString Relative(const FString& Path) const;
		void IndexAction(FName Slot, FDreamSkillAction& Action, FCompiledSet& Out) const;
		void IndexRig(const Lang::FDocument& Doc, const Lang::FNode& Rig, FName Slot, FName Action, FCompiledSet& Out) const;
		void Finish(FCompiledSet& Out) const;
	};

	bool BindAction(FInput& Input, const Lang::FDocument& Doc, FName Slot, FDreamSkillAction& Action,
		FCompiledSet& Set, TArray<FIssue>& Issues);
}
