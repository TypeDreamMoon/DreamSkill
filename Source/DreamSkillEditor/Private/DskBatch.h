// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskClipBatch.h"
#include "DskWorkspace.h"

namespace UE::DreamSkill::Editor::Batch
{
	enum class EOperation : uint8 { Paste, Shift, Delete, RenameAction, RenameSlot };

	struct FSelection
	{
		FName State;
		TArray<FGuid> Clips;
		TArray<FName> Targets;
		int32 Milliseconds = 0;
		FString Name;
	};

	struct FClipboard
	{
		FClipClipboard Clips;
		FName Source;
		FGuid Session;
		FString CrossSkillLimit, Version;

		bool Copy(const FWorkspace& Doc, const FSelection& Selection, FString& Error);
	};

	/** Only the reviewed text can be committed, and only to its source session and revision. */
	class FPlan
	{
	public:
		bool Prepare(const FWorkspace& Doc, EOperation Op, const FSelection& Selection, const FClipboard& Clipboard, FString& Report);
		bool Apply(FWorkspace& Doc, FString& Report);
		bool Ready() const { return !Values.IsEmpty(); }
		FName ResultState() const { return State; }

	private:
		FGuid Session;
		FString Version, Expected, Focus;
		FName State;
		TMap<FString, FString> Values;
	};

	bool Rename(FWorkspace& Doc, FName Source, const FString& Name, bool bSlot, FName& Result, FString& Error);
}
