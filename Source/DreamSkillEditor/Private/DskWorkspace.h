// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCompiler.h"

namespace UE::DreamSkill::Editor
{
	/** One in-memory source closure. Files, diagnostics and undo steps use set-relative paths. */
	class FWorkspace
	{
	public:
		bool Open(const FString& SetPath, FString& Error);
		bool Validate();
		bool Save(FString& Error);
		/** Commit the current validated draft as a unit, preserving selection and undo history. */
		bool SaveAll(FString& Error);
		bool Select(const FString& Relative);
		void Edit(FString Text, bool bTyping = false);
		bool Undo(bool bRedo = false);
		bool CanUndo(bool bRedo = false) const { return !(bRedo ? Future : Past).IsEmpty(); }
		bool MoveClip(const FGuid& Id, int32 StartMs, int32 EndMs, FString& Error);
		/** Translate distinct clips in one action as a single validated undo step. */
		bool MoveClips(TConstArrayView<FGuid> Ids, int32 DeltaMs, FString& Error);
		bool Dirty() const;
		bool Dirty(const FString& File) const;
		bool Valid() const { return bValid; }
		const FString& Current() const { return Active; }
		const FString& Root() const { return Folder; }
		const FString& EntryFile() const { return Entry; }
		FGuid SessionId() const { return Session; }
		const FString& Text() const;
		FString Draft(const FString& File) const;
		bool MatchesDisk(const FString& File) const;
		bool ApplyDraft(const FString& File, FString Value, FString& Error, TFunction<bool(const FWorkspace&)> Check = {});
		/** Validate all replacements together and record one undo step. */
		bool ApplyDrafts(TMap<FString, FString> Values, FString Focus, FString& Error, TFunction<bool(const FWorkspace&)> Check = {});
		/** Detached working copy for structured preflight, without copying the history. */
		FWorkspace Snapshot() const;
		TArray<FString> Files() const;
		const Compiler::FCompiledSet& Set() const { return Result; }
		const TArray<Compiler::FIssue>& Diagnostics() const { return Issues; }
		const FDreamSkillAction* FindAction(FName State) const;
		TArray<FName> States() const;

	private:
		struct FBuffer
		{
			FString Saved, Draft;
			bool bBom = false;
		};

		struct FEdit
		{
			FString File, Before, After;
		};

		struct FChange
		{
			FString Focus;
			TArray<FEdit> Edits;
		};

		static bool Read(const FString& Path, FBuffer& Out);
		bool Resolve(const FString& Path, FString& Out);
		void Record(const FString& File, FString Before, bool bTyping);
		void RememberGroup(const FChange& Change);

		FGuid Session;
		TSet<FString> Grouped;
		FString Folder, Entry, Active;
		TMap<FString, FBuffer> Buffers;
		TArray<FChange> Past, Future;
		Compiler::FCompiledSet Result;
		TArray<Compiler::FIssue> Issues;
		double LastTyped = 0;
		bool bValid = false;
	};
}
