// Copyright DreamMoon. All Rights Reserved.

#include "DskPreviewProfile.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace UE::DreamSkill::Editor
{
	namespace ProfileFile
	{
		constexpr int32 MaxBytes = 256 * 1024;

		static bool Plain(FString Path)
		{
			auto& FS = FPlatformFileManager::Get().GetPlatformFile();
			while (!Path.IsEmpty())
			{
				if (FS.IsSymlink(*Path) == ESymlinkResult::Symlink) { return false; }
				const FString Parent = FPaths::GetPath(Path);
				if (Parent == Path) { break; }
				Path = Parent;
			}
			return true;
		}

		static bool Reference(const FString& Value)
		{
			return !Value.IsEmpty() && Value.Len() < NAME_SIZE && !Value.Contains(TEXT(":")) &&
				!Value.StartsWith(TEXT("/Script/")) && !Value.StartsWith(TEXT("/Temp/")) &&
				!Value.StartsWith(TEXT("/Memory/")) && FPackageName::IsValidObjectPath(Value);
		}

		static bool Parse(const FString& Text, FDskPreviewProfile& Value)
		{
			TSharedPtr<FJsonObject> Json;
			double Version = 0;
			if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json ||
				!Json->TryGetNumberField(TEXT("Version"), Version) || Version != 1) { return false; }
			auto Asset = [&](const TCHAR* Key, FSoftObjectPath& Out)
			{
				if (!Json->HasField(Key)) { return true; }
				FString Name;
				if (!Json->TryGetStringField(Key, Name) || !Reference(Name)) { return false; }
				Out = FSoftObjectPath(Name);
				return true;
			};
			auto Frame = [&](const TCHAR* Key, FTransform& Out)
			{
				if (!Json->HasField(Key)) { return true; }
				FString Name;
				return Json->TryGetStringField(Key, Name) && Out.InitFromString(Name) && Out.IsValid()
					&& Out.GetScale3D().GetMin() > UE_SMALL_NUMBER && Out.GetScale3D().GetMax() <= 1000.
					&& Out.GetTranslation().GetAbsMax() <= 100000.;
			};
			if (!Asset(TEXT("Mesh"), Value.Mesh) || Value.Mesh.IsNull() ||
				!Asset(TEXT("Weapon"), Value.Weapon) || !Asset(TEXT("Opponent"), Value.Opponent) ||
				!Asset(TEXT("Idle"), Value.Idle) || !Asset(TEXT("Flinch"), Value.Flinch) ||
				!Frame(TEXT("MeshToActor"), Value.MeshToActor) || !Frame(TEXT("Grip"), Value.Grip)) { return false; }
			if (Json->HasField(TEXT("Socket")))
			{
				FString Socket;
				if (!Json->TryGetStringField(TEXT("Socket"), Socket) || Socket.Len() >= NAME_SIZE) { return false; }
				Value.Socket = FName(*Socket);
			}
			if (!Value.Weapon.IsNull() && Value.Socket.IsNone()) { return false; }
			if (Json->HasField(TEXT("LockRootMotion")) && !Json->TryGetBoolField(TEXT("LockRootMotion"), Value.bLockRootMotion)) { return false; }
			const TSharedPtr<FJsonObject>* Assets = nullptr;
			if (!Json->TryGetObjectField(TEXT("Resources"), Assets) || !Assets || !*Assets ||
				(*Assets)->Values.Num() > 512) { return false; }
			for (const auto& Pair : (*Assets)->Values)
			{
				const FString Name(*Pair.Key);
				FString Path;
				if (Name.IsEmpty() || Name.Len() >= NAME_SIZE || !Pair.Value || !Pair.Value->TryGetString(Path)
					|| !Reference(Path)) { return false; }
				const FName Key(*Name);
				if (Key.IsNone() || Value.Resources.Contains(Key)) { return false; }
				Value.Resources.Add(Key, FSoftObjectPath(Path));
			}
			return true;
		}
	}

	FString FDskPreviewProfile::Path(const FString& Entry)
	{
		return FPaths::ChangeExtension(Entry, TEXT("preview.json"));
	}

	bool FDskPreviewProfile::Read(const FString& Entry, FDskPreviewProfile& Out, FString& Revision, FString& Error)
	{
		Error.Reset();
		const FString File = Path(Entry);
		FDskPreviewProfile Next;
		FString Text;
		if (!ProfileFile::Plain(File) || (FPaths::FileExists(File) &&
			(IFileManager::Get().FileSize(*File) > ProfileFile::MaxBytes || !FFileHelper::LoadFileToString(Text, *File) ||
			!ProfileFile::Parse(Text, Next))))
		{
			Error = TEXT("预览配置无效或不可读取  ") + FPaths::GetCleanFilename(File);
			return false;
		}
		Out = MoveTemp(Next);
		Revision = MoveTemp(Text);
		return true;
	}

	bool FDskPreviewProfile::Write(const FString& Entry, FString& Revision, FString& Error) const
	{
		if (!Entry.EndsWith(TEXT(".dsks")) || !FPaths::FileExists(Entry))
		{
			Error = TEXT("请先保存技能集。");
			return false;
		}
		auto Root = MakeShared<FJsonObject>();
		Root->SetNumberField(TEXT("Version"), 1);
		auto Asset = [&](const TCHAR* Key, const FSoftObjectPath& Value)
		{
			if (!Value.IsNull()) { Root->SetStringField(Key, Value.ToString()); }
		};
		Asset(TEXT("Mesh"), Mesh);
		Asset(TEXT("Weapon"), Weapon);
		Asset(TEXT("Opponent"), Opponent);
		Asset(TEXT("Idle"), Idle);
		Asset(TEXT("Flinch"), Flinch);
		Root->SetStringField(TEXT("Socket"), Socket.ToString());
		Root->SetStringField(TEXT("Grip"), Grip.ToString());
		Root->SetStringField(TEXT("MeshToActor"), MeshToActor.ToString());
		Root->SetBoolField(TEXT("LockRootMotion"), bLockRootMotion);
		auto Items = MakeShared<FJsonObject>();
		TArray<FName> Keys;
		Resources.GetKeys(Keys);
		Keys.Sort(FNameLexicalLess());
		for (FName Key : Keys) { Items->SetStringField(Key.ToString(), Resources.FindChecked(Key).ToString()); }
		Root->SetObjectField(TEXT("Resources"), Items);
		FString Text;
		FDskPreviewProfile Verify;
		if (!FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text)) ||
			FTCHARToUTF8(*Text).Length() > ProfileFile::MaxBytes || !ProfileFile::Parse(Text, Verify))
		{
			Error = TEXT("请检查骨骼网格、挂点、变换和资源路径。");
			return false;
		}
		FString Actual;
		if (!Read(Entry, Verify, Actual, Error)) { return false; }
		if (Actual != Revision)
		{
			Error = TEXT("预览配置已在外部更改，请重新载入后再保存。");
			return false;
		}
		const FString File = Path(Entry);
		const FString Temp = File + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		auto& Files = IFileManager::Get();
		if (!FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &Files, FILEWRITE_NoReplaceExisting))
		{
			Error = TEXT("无法写入临时预览配置。");
			return false;
		}
		// IFileManager::Move with replacement deletes the old file before attempting
		// the rename. Keep it alongside the staged profile until installation succeeds.
		auto& Disk = FPlatformFileManager::Get().GetPlatformFile();
		const FString Original = Temp + TEXT(".original");
		const bool bReplacing = !Revision.IsEmpty();
		if (bReplacing && (Disk.IsReadOnly(*File) || !Disk.MoveFile(*Original, *File)))
		{
			Disk.DeleteFile(*Temp);
			Error = TEXT("无法保存预览配置，请检查写入权限。");
			return false;
		}
		if ((bReplacing && (!FFileHelper::LoadFileToString(Actual, *Original) || Actual != Revision)) ||
			Disk.FileExists(*File) || !Disk.MoveFile(*File, *Temp))
		{
			Disk.DeleteFile(*Temp);
			Error = TEXT("预览配置已变化或无法替换。");
			if (bReplacing && (Disk.FileExists(*File) || !Disk.MoveFile(*File, *Original)))
			{
				Error += TEXT("原文件保留在  ") + Original;
			}
			return false;
		}
		Revision = MoveTemp(Text);
		if (bReplacing && !Disk.DeleteFile(*Original)) { Error = TEXT("已保存，备份保留在  ") + Original; }
		return true;
	}
}
