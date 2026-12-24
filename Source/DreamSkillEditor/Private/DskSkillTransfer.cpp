// Copyright DreamMoon. All Rights Reserved.

#include "DskSkillTransfer.h"
#include "DskPreviewProfile.h"
#include "DskWorkspace.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace UE::DreamSkill::Editor::Transfer
{
	static bool PlainPath(FString Path)
	{
		auto& FS = FPlatformFileManager::Get().GetPlatformFile();
		while (!Path.IsEmpty())
		{
			if (FS.IsSymlink(*Path) == ESymlinkResult::Symlink) { return false; }
			auto Next = FPaths::GetPath(Path);
			if (Path == Next) { break; }
			Path = MoveTemp(Next);
		}
		return true;
	}

	static bool ValidReference(const FString& Name, const FString& Path)
	{
		return !Name.IsEmpty() && Name.Len() < NAME_SIZE && !Name.Equals(TEXT("None"), ESearchCase::IgnoreCase) &&
			!Path.StartsWith(TEXT("/Script/")) && !Path.StartsWith(TEXT("/Temp/")) &&
			!Path.Contains(TEXT(":")) && FPackageName::IsValidObjectPath(Path);
	}

	FString Sidecar(const FString& SetPath)
	{
		return FPaths::ChangeExtension(SetPath, TEXT("dskbindings.json"));
	}

	bool Read(const FString& SetPath, FBindings& Out, FString& Error)
	{
		Error.Reset();
		Out = {};
		const auto File = Sidecar(SetPath);
		if (!FPaths::FileExists(File)) { return true; }
		FString Text, State;
		int32 Version = 0;
		TSharedPtr<FJsonObject> Root;
		const TSharedPtr<FJsonObject>* Items = nullptr;
		if (!PlainPath(File) || IFileManager::Get().FileSize(*File) > 262144 || !FFileHelper::LoadFileToString(Text, *File) ||
			!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root ||
			!Root->TryGetNumberField(TEXT("Version"), Version) || Version != 1 || !Root->TryGetStringField(TEXT("State"), State) ||
			State.IsEmpty() || State.Len() >= NAME_SIZE || !Root->TryGetObjectField(TEXT("Assets"), Items) ||
			!Items || !Items->IsValid() || (*Items)->Values.Num() > 128)
		{
			Error = TEXT("无法读取预览资源清单  ") + FPaths::GetCleanFilename(File);
			return false;
		}
		FBindings Result;
		Result.State = FName(*State);
		for (const auto& Pair : (*Items)->Values)
		{
			const FString Name(*Pair.Key);
			FString Path;
			if (!Pair.Value || Pair.Value->Type != EJson::String || !Pair.Value->TryGetString(Path) ||
				!ValidReference(Name, Path) || Result.References.Contains(FName(*Name)))
			{
				Error = TEXT("预览资源清单中存在无效或重复的引用  ") + Name;
				return false;
			}
			Result.References.Add(FName(*Name), FSoftObjectPath(Path));
		}
		Out = MoveTemp(Result);
		return true;
	}

	bool Write(const FString& SetPath, const FBindings& Data, FString& Error)
	{
		Error.Reset();
		if (!Data.References.Num()) { return true; }
		auto Json = MakeShared<FJsonObject>();
		auto Assets = MakeShared<FJsonObject>();
		const auto File = Sidecar(SetPath);
		if (Data.State.IsNone() || Data.References.Num() > 128 || !PlainPath(File) || FPaths::FileExists(File))
		{
			Error = TEXT("预览资源清单无法创建或已存在  ") + File; return false;
		}
		TArray<FName> Keys;
		Data.References.GetKeys(Keys);
		Keys.Sort(FNameLexicalLess());
		for (FName Key : Keys)
		{
			const auto Path = Data.References.FindChecked(Key).ToString();
			if (!ValidReference(Key.ToString(), Path)) { Error = TEXT("请先保存预览资源  ") + Key.ToString(); return false; }
			Assets->SetStringField(Key.ToString(), Path);
		}
		Json->SetNumberField(TEXT("Version"), 1);
		Json->SetStringField(TEXT("State"), Data.State.ToString());
		Json->SetObjectField(TEXT("Assets"), Assets);
		FString Text;
		if (!FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Text)) ||
			!FFileHelper::SaveStringToFile(Text, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
				&IFileManager::Get(), FILEWRITE_NoReplaceExisting))
		{
			Error = TEXT("写入预览资源清单失败  ") + File; return false;
		}
		return true;
	}

	static bool SafeSource(const FString& Relative)
	{
		if (!FPaths::IsRelative(Relative) || Relative.Contains(TEXT("\\")) || Relative.Contains(TEXT(":")) ||
			Relative.Contains(TEXT("//"))) { return false; }
		TArray<FString> Segments;
		Relative.ParseIntoArray(Segments, TEXT("/"), false);
		for (const auto& Part : Segments)
		{
			if (Part.IsEmpty() || Part == TEXT(".") || Part == TEXT("..") || Part.EndsWith(TEXT(".")) ||
				Part.EndsWith(TEXT(" ")) || Part != FPaths::MakeValidFileName(Part)) { return false; }
		}
		const auto Ext = FPaths::GetExtension(Relative).ToLower();
		return Ext == TEXT("dsks") || Ext == TEXT("dsk") || Ext == TEXT("dskl") || Ext == TEXT("dtr") || Ext == TEXT("dstage");
	}

	bool Export(const FWorkspace& Doc, const FString& Parent, FString& OutSetPath, FString& Error)
	{
		OutSetPath.Reset();
		Error.Reset();
		if (!Doc.Valid() || Parent.IsEmpty() || !SafeSource(Doc.EntryFile())) { Error = TEXT("先校验技能集，再选择目标目录。"); return false; }
		const FString Target = FPaths::ConvertRelativePathToFull(Parent) / Doc.Set().SetId.ToString();
		auto& Disk = FPlatformFileManager::Get().GetPlatformFile();
		auto Available = [&]()
		{
			return PlainPath(Target) && !FPaths::IsUnderDirectory(Target, Doc.Root()) &&
				!Disk.DirectoryExists(*Target) && !Disk.FileExists(*Target);
		};
		if (!Available()) { Error = TEXT("目标已存在、位于源目录内或包含链接。请选择新的目录。"); return false; }
		TMap<FString, FString> Snapshot;
		for (const auto& Source : Doc.Set().Dependencies)
		{
			if (!SafeSource(Source) || !PlainPath(Doc.Root() / Source) || !Doc.MatchesDisk(Source))
			{
				Error = TEXT("源文件路径无效或已在外部改变  ") + Source; return false;
			}
			Snapshot.Add(Source, Doc.Draft(Source));
		}
		if (!Snapshot.Contains(Doc.EntryFile())) { Error = TEXT("技能集入口不在依赖列表中。"); return false; }
		FBindings Assets;
		if (!Read(Doc.Root() / Doc.EntryFile(), Assets, Error)) { return false; }
		FDskPreviewProfile Profile;
		FString ProfileText;
		if (!FDskPreviewProfile::Read(Doc.Root() / Doc.EntryFile(), Profile, ProfileText, Error)) { return false; }
		if (!ProfileText.IsEmpty())
		{
			Snapshot.Add(FDskPreviewProfile::Path(Doc.EntryFile()), ProfileText);
			for (const auto& ParentSource : Profile.Ancestors)
			{
				Snapshot.Add(ParentSource.Key, ParentSource.Value);
			}
		}
		if (Assets.References.Num() && !Doc.FindAction(Assets.State))
		{
			Error = TEXT("入口动作已改名，请先修正预览资源清单。"); return false;
		}
		const auto Stage = FPaths::GetPath(Target) / (TEXT(".dsk-transfer-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
		if (!Disk.CreateDirectoryTree(*FPaths::GetPath(Target)) || !PlainPath(Stage) || !Disk.CreateDirectory(*Stage))
		{
			Error = TEXT("无法创建迁移暂存目录。"); return false;
		}
		TArray<FString> Own;
		for (const auto& Pair : Snapshot)
		{
			const auto File = Stage / Pair.Key;
			if (!FPaths::IsUnderDirectory(File, Stage) || !Disk.CreateDirectoryTree(*FPaths::GetPath(File)) ||
				!PlainPath(File) || !FFileHelper::SaveStringToFile(Pair.Value, *File,
					FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
			{
				Error = TEXT("无法导出  ") + Pair.Key; break;
			}
			Own.Add(File);
		}
		const auto Entry = Stage / Doc.EntryFile();
		if (Error.IsEmpty() && Assets.References.Num() && Write(Entry, Assets, Error)) { Own.Add(Sidecar(Entry)); }
		if (Error.IsEmpty())
		{
			FWorkspace Copy;
			FBindings RoundTrip;
			FDskPreviewProfile CopyProfile;
			FString CopyRevision;
			if (Copy.Open(Entry, Error) && Copy.Valid() && Copy.Set().Fingerprint == Doc.Set().Fingerprint &&
				Read(Entry, RoundTrip, Error) && RoundTrip.State == Assets.State &&
				FDskPreviewProfile::Read(Entry, CopyProfile, CopyRevision, Error) && CopyRevision == ProfileText &&
				CopyProfile.Ancestors.OrderIndependentCompareEqual(Profile.Ancestors) &&
				RoundTrip.References.OrderIndependentCompareEqual(Assets.References) && Available() && Disk.MoveFile(*Target, *Stage))
			{
				OutSetPath = Target / Doc.EntryFile();
				return true;
			}
			if (Error.IsEmpty()) { Error = TEXT("副本复编失败、内容不一致或目标已被占用。"); }
		}
		// Remove only files written in this attempt. Never delete a destination or traverse a link.
		if (PlainPath(Stage))
		{
			for (const auto& File : Own) { if (PlainPath(File)) { Disk.DeleteFile(*File); } }
			if (!Disk.DeleteDirectory(*Stage)) { Error += TEXT("  暂存目录保留  ") + Stage; }
		}
		return false;
	}
}
