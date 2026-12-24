// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FConfigFile;

namespace UE::DreamSkill::Editor
{
	struct FSetBookmark
	{
		FString Path;
		FName Action;
		int32 TimeMs = 0;
	};

	/** Only source locations and playheads. Drafts and preview objects never enter the ini. */
	struct FRecentSets
	{
		static constexpr int32 Limit = 8;
		TArray<FSetBookmark> Entries;
		bool bResume = false;

		void Remember(FSetBookmark Item);
		void Load(const FConfigFile& File);
		void Save(FConfigFile& File) const;
	};
}
