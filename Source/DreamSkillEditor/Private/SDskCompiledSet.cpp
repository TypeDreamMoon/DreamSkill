// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DesktopPlatformModule.h"
#include "DreamSkillDefinition.h"
#include "Framework/Application/SlateApplication.h"
#include "IDesktopPlatform.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Editor
{
	namespace SourceLink
	{
		// External build paths are hashed. A matching basename alone cannot establish ownership.
		static bool Matches(const UDreamSkillSet& Asset, const FString& File, bool bAllowCopy)
		{
			FWorkspace Probe;
			FString Error;
			if (!Probe.Open(File, Error) || !Probe.Valid() || Probe.Set().SetId != Asset.SetId) { return false; }
			return Probe.Set().SourceFile == Asset.SourceFile ||
				(bAllowCopy && !Asset.Fingerprint.IsEmpty() && Probe.Set().Fingerprint == Asset.Fingerprint);
		}

		static FString ProjectSource(const FString& Relative)
		{
			if (!Relative.EndsWith(TEXT(".dsks")) || !FPaths::IsRelative(Relative)
				|| Relative.StartsWith(TEXT("External/")) || Relative.Contains(TEXT(":"))) { return {}; }
			const FString Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
			const FString File = FPaths::ConvertRelativePathToFull(Base, Relative);
			return FPaths::IsUnderDirectory(File, Base) && FPaths::FileExists(File) ? File : FString();
		}
	}

	void SDskWorkspace::OpenCompiledSet(const UDreamSkillSet& Asset)
	{
		FString Path = SourceLink::ProjectSource(Asset.SourceFile);
		if (Path.IsEmpty())
		{
			for (const FSetBookmark& Item : Recent.Entries)
			{
				if (FPaths::GetCleanFilename(Item.Path) == FPaths::GetCleanFilename(Asset.SourceFile)
					&& SourceLink::Matches(Asset, Item.Path, false))
				{
					Path = Item.Path;
					break;
				}
			}
		}
		if (Path.IsEmpty())
		{
			auto* Desktop = FDesktopPlatformModule::Get();
			TArray<FString> ChosenPaths;
			const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
			const FString Folder = Plugin ? Plugin->GetBaseDir() / TEXT("Examples") : FPaths::ProjectDir();
			if (!Desktop || !Desktop->OpenFileDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared()),
				TEXT("定位技能集源码"), Folder, FPaths::GetCleanFilename(Asset.SourceFile), TEXT("Skill set (*.dsks)|*.dsks"), 0, ChosenPaths)
				|| !ChosenPaths.Num()) { return; }
			if (!SourceLink::Matches(Asset, ChosenPaths[0], true))
			{
				Status = TEXT("所选文件的技能集、来源或内容与资产不匹配。可用「文件 → 打开技能集」单独编辑。");
				return;
			}
			Path = ChosenPaths[0];
		}
		if (!Document->Root().IsEmpty() && FPaths::IsSamePath(Document->Root() / Document->EntryFile(), Path))
		{
			FocusPane(EPane::Source);
			Status = TEXT("技能集已打开，保留当前草稿。");
			return;
		}
		if (ConfirmDiscard() && Open(Path) && Document->Valid() && Document->Set().Fingerprint != Asset.Fingerprint)
		{
			Status = TEXT("源码与已生成的资产存在差异。请确认版本再重新生成。");
		}
	}
}
