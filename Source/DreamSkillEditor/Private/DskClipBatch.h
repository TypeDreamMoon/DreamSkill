// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Editor
{
	class FWorkspace;

	/** Detached source-order snapshot. Times are relative to the earliest selected clip. */
	struct FClipClipboard
	{
		int32 Num() const { return Items.Num(); }
		bool AllTracksMatch(TFunctionRef<bool(FName)> Allows) const
		{
			for (const auto& Item : Items) { if (!Allows(FName(*Item.Track))) { return false; } }
			return true;
		}

	private:
		struct FItem
		{
			FString Track, Verb, Arguments;
			int32 StartMs, EndMs;
		};
		TArray<FItem> Items;
		friend bool CopyClips(const FWorkspace&, FName, TConstArrayView<FGuid>, FClipClipboard&, FString&);
		friend bool PasteClips(FWorkspace&, FName, int32, const FClipClipboard&, TArray<FGuid>&, FString&);
	};

	bool CopyClips(const FWorkspace& Workspace, FName State, TConstArrayView<FGuid> Ids, FClipClipboard& Out, FString& Error);
	bool PasteClips(FWorkspace& Workspace, FName State, int32 AtMs, const FClipClipboard& Clipboard, TArray<FGuid>& OutIds, FString& Error);
	bool DeleteClips(FWorkspace& Workspace, FName State, TConstArrayView<FGuid> Ids, FString& Error);
}
