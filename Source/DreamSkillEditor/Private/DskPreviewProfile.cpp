// Copyright DreamMoon. All Rights Reserved.

#include "DskPreviewProfile.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

namespace UE::DreamSkill::Editor
{
	namespace ProfileFile
	{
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

		static bool Load(const FString& Full, FString& Text)
		{
			if (!Plain(Full)) { return false; }
			const int64 Size = IFileManager::Get().FileSize(*Full);
			return Size > 0 && Size <= Compiler::FResolvedProfile::MaxBytes && FFileHelper::LoadFileToString(Text, *Full);
		}

		static bool Resolve(const FString& File, const FString& Text, FDskPreviewProfile& Out, FString& Error)
		{
			const FString Name = FPaths::GetCleanFilename(File);
			FDskPreviewProfile Next;
			auto ReadText = [&](const FString& Key, FString& Body)
			{
				if (Key == Name) { Body = Text; return true; }
				if (!Load(FPaths::GetPath(File) / Key, Body)) { return false; }
				Next.Ancestors.Add(Key, Body);
				return true;
			};
			if (!Compiler::ResolveProfile(Name, ReadText, Next, Error)) { return false; }
			Out = MoveTemp(Next);
			return true;
		}

		static bool Serialize(const FDskPreviewProfile& Profile, FString& Text, FString& Error)
		{
			Compiler::FResolvedProfile Base;
			const FString Parent = Profile.BaseFile();
			const bool bDelta = !Parent.IsEmpty();
			if (bDelta && !Compiler::ResolveProfile(Parent, [&Profile](const FString& File, FString& Body)
			{
				const auto* Value = Profile.Ancestors.Find(File);
				if (Value) { Body = *Value; }
				return Value != nullptr;
			}, Base, Error)) { return false; }

			const auto Root = MakeShared<FJsonObject>();
			Root->SetNumberField(TEXT("Version"), bDelta ? 2 : 1);
			if (bDelta) { Root->SetStringField(TEXT("Base"), Parent); }
			auto Asset = [&](const TCHAR* Key, const FSoftObjectPath& Value, const FSoftObjectPath& Inherited)
			{
				if (Value == Inherited) { return; }
				if (Value.IsNull()) { Root->SetField(Key, MakeShared<FJsonValueNull>()); }
				else { Root->SetStringField(Key, Value.ToString()); }
			};
			Asset(TEXT("Mesh"), Profile.Mesh, Base.Mesh);
			Asset(TEXT("Weapon"), Profile.Weapon, Base.Weapon);
			Asset(TEXT("Opponent"), Profile.Opponent, Base.Opponent);
			Asset(TEXT("Idle"), Profile.Idle, Base.Idle);
			Asset(TEXT("Flinch"), Profile.Flinch, Base.Flinch);
			Asset(TEXT("ReferencePose"), Profile.ReferencePose, Base.ReferencePose);
			if (!bDelta || Profile.Socket != Base.Socket) { Root->SetStringField(TEXT("Socket"), Profile.Socket.ToString()); }
			if (!bDelta || !Profile.Grip.Equals(Base.Grip, 1.e-6)) { Root->SetStringField(TEXT("Grip"), Profile.Grip.ToString()); }
			if (!bDelta || !Profile.MeshToActor.Equals(Base.MeshToActor, 1.e-6))
			{
				Root->SetStringField(TEXT("MeshToActor"), Profile.MeshToActor.ToString());
			}
			if (!bDelta || Profile.bLockRootMotion != Base.bLockRootMotion)
			{
				Root->SetBoolField(TEXT("LockRootMotion"), Profile.bLockRootMotion);
			}
			const auto Items = MakeShared<FJsonObject>();
			TArray<FName> Keys;
			Profile.Resources.GetKeys(Keys);
			for (const auto& Pair : Base.Resources)
			{
				if (!Profile.Resources.Contains(Pair.Key)) { Keys.Add(Pair.Key); }
			}
			Keys.Sort(FNameLexicalLess());
			for (FName Key : Keys)
			{
				if (const auto* AssetPath = Profile.Resources.Find(Key))
				{
					if (AssetPath->IsNull()) { Error = TEXT("无效的资源路径  ") + Key.ToString(); return false; }
					if (Base.Resources.FindRef(Key) != *AssetPath) { Items->SetStringField(Key.ToString(), AssetPath->ToString()); }
				}
				else { Items->SetField(Key.ToString(), MakeShared<FJsonValueNull>()); }
			}
			if (!bDelta || Items->Values.Num()) { Root->SetObjectField(TEXT("Resources"), Items); }
			if (FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text))) { return true; }
			Error = TEXT("无法序列化预览配置。");
			return false;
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
		if (ProfileFile::Plain(File) && !FPaths::FileExists(File))
		{
			Out = {};
			Revision.Reset();
			return true;
		}
		FString Text;
		if (!ProfileFile::Load(File, Text))
		{
			Error = TEXT("预览配置不可读取或过大  ") + FPaths::GetCleanFilename(File);
			return false;
		}
		if (!ProfileFile::Resolve(File, Text, Out, Error)) { return false; }
		Revision = MoveTemp(Text);
		return true;
	}

	bool FDskPreviewProfile::FromBase(const FString& Entry, const FString& Parent, FDskPreviewProfile& Out, FString& Error)
	{
		const auto Root = MakeShared<FJsonObject>();
		Root->SetNumberField(TEXT("Version"), 2);
		Root->SetStringField(TEXT("Base"), Parent);
		FString Text;
		return FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text))
			&& ProfileFile::Resolve(Path(Entry), Text, Out, Error);
	}

	bool FDskPreviewProfile::CreateShared(const FString& Entry, const FString& Id, FString& Error) const
	{
		Error.Reset();
		if (Id.IsEmpty() || Id.Len() > 96 || !Entry.EndsWith(TEXT(".dsks")) || !FPaths::FileExists(Entry))
		{
			Error = TEXT("请输入 1 到 96 个字符的公共配置名称。");
			return false;
		}
		for (TCHAR C : Id)
		{
			if (C != TEXT('_') && !FChar::IsAlnum(C))
			{
				Error = TEXT("公共配置名称只允许字母、数字和下划线。");
				return false;
			}
		}
		const FString Stem = FPaths::GetPath(Entry) / Id;
		const FString File = Stem + TEXT(".preview.json");
		auto& Disk = FPlatformFileManager::Get().GetPlatformFile();
		if (!ProfileFile::Plain(File) || Disk.FileExists(*File) || Disk.FileExists(*(Stem + TEXT(".dsks"))))
		{
			Error = TEXT("该名称已被同目录技能集或预览配置占用，或目标目录包含链接。");
			return false;
		}
		FDskPreviewProfile Standalone = *this, Verify;
		Standalone.Detach();
		FString Text;
		if (!ProfileFile::Serialize(Standalone, Text, Error) || !ProfileFile::Resolve(File, Text, Verify, Error)) { return false; }
		const FString Temp = File + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		if (!FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
			&IFileManager::Get(), FILEWRITE_NoReplaceExisting))
		{
			Error = TEXT("无法写入暂存文件。");
			return false;
		}
		if (Disk.FileExists(*File) || Disk.FileExists(*(Stem + TEXT(".dsks"))) || !Disk.MoveFile(*File, *Temp))
		{
			Disk.DeleteFile(*Temp);
			Error = TEXT("无法创建公共配置，原有文件保持不变。");
			return false;
		}
		return true;
	}

	bool FDskPreviewProfile::Write(const FString& Entry, FString& Revision, FString& Error) const
	{
		if (!Entry.EndsWith(TEXT(".dsks")) || !FPaths::FileExists(Entry))
		{
			Error = TEXT("请先保存技能集。");
			return false;
		}
		const FString File = Path(Entry);
		FString Text, Actual;
		FDskPreviewProfile Verify;
		if (!ProfileFile::Serialize(*this, Text, Error) || !ProfileFile::Resolve(File, Text, Verify, Error)) { return false; }
		if (!Ancestors.OrderIndependentCompareEqual(Verify.Ancestors))
		{
			Error = TEXT("公共配置已在外部更改，请重新载入后再保存。");
			return false;
		}
		if (!Read(Entry, Verify, Actual, Error)) { return false; }
		if (Actual != Revision)
		{
			Error = TEXT("预览配置已在外部更改，请重新载入后再保存。");
			return false;
		}
		if (Text == Actual) { return true; }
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
			!ProfileFile::Resolve(File, Text, Verify, Error) || !Ancestors.OrderIndependentCompareEqual(Verify.Ancestors) ||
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
