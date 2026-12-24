// Copyright DreamMoon. All Rights Reserved.

#include "DskRecentSets.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Editor
{
	static const TCHAR* const RecentSection = TEXT("DreamSkill.RecentSets");

	void FRecentSets::Remember(FSetBookmark Item)
	{
		if (!Item.Path.EndsWith(TEXT(".dsks"))) { return; }
		Item.Path = FPaths::ConvertRelativePathToFull(Item.Path);
		FPaths::NormalizeFilename(Item.Path);
		Item.TimeMs = FMath::Max(0, Item.TimeMs);
		Entries.RemoveAll([&Item](const FSetBookmark& Other) { return FPaths::IsSamePath(Item.Path, Other.Path); });
		Entries.Insert(MoveTemp(Item), 0);
		if (Entries.Num() > Limit) { Entries.SetNum(Limit); }
	}

	void FRecentSets::Load(const FConfigFile& File)
	{
		Entries.Reset();
		bResume = false;
		File.GetBool(RecentSection, TEXT("Resume"), bResume);
		for (int32 I = Limit - 1; I >= 0; --I)
		{
			FSetBookmark Item;
			if (!File.GetString(RecentSection, *FString::Printf(TEXT("Path%d"), I), Item.Path)
				|| FPaths::IsRelative(Item.Path) || !Item.Path.EndsWith(TEXT(".dsks"))) { continue; }
			FString State;
			File.GetString(RecentSection, *FString::Printf(TEXT("Action%d"), I), State);
			if (State.Len() < NAME_SIZE) { Item.Action = FName(*State); }
			File.GetInt(RecentSection, *FString::Printf(TEXT("Ms%d"), I), Item.TimeMs);
			Remember(MoveTemp(Item));
		}
	}

	void FRecentSets::Save(FConfigFile& File) const
	{
		File.SetBool(RecentSection, TEXT("Resume"), bResume);
		for (int32 I = 0; I < Limit; ++I)
		{
			const FSetBookmark Item = Entries.IsValidIndex(I) ? Entries[I] : FSetBookmark{};
			File.SetString(RecentSection, *FString::Printf(TEXT("Path%d"), I), *Item.Path);
			File.SetString(RecentSection, *FString::Printf(TEXT("Action%d"), I), *Item.Action.ToString());
			File.SetInt64(RecentSection, *FString::Printf(TEXT("Ms%d"), I), Item.TimeMs);
		}
	}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRecentSetTest, "DreamSkill.Editor.Workspace.RecentSets",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FRecentSetTest::RunTest(const FString&)
	{
		FRecentSets History;
		for (int32 I = 0; I < 12; ++I) { History.Remember({ FString::Printf(TEXT("%d/Rin.dsks"), I), NAME_None, 0 }); }
		History.Remember({ TEXT("8/./Rin.dsks"), TEXT("Blade.Hold"), 1450 });
		History.Remember({ TEXT("Bad.dsk"), NAME_None, 0 });
		History.bResume = true;
		FConfigFile Config;
		History.Save(Config);
		FRecentSets Read;
		Read.Load(Config);
		TestEqual(TEXT("Bounded across duplicate names and paths"), Read.Entries.Num(), FRecentSets::Limit);
		TestTrue(TEXT("Action and time survive ini"), Read.bResume && Read.Entries.Num() &&
			Read.Entries[0].Action == TEXT("Blade.Hold") && Read.Entries[0].TimeMs == 1450 &&
			Read.Entries[0].Path.EndsWith(TEXT("/8/Rin.dsks")));
		FRecentSets().Save(Config);
		Read.Load(Config);
		TestTrue(TEXT("Clear removes stale paths"), !Read.bResume && Read.Entries.IsEmpty());
		return true;
	}
}
#endif
