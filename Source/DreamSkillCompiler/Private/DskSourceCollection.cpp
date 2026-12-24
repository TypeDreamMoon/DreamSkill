// Copyright DreamMoon. All Rights Reserved.

#include "DskSourceCollection.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Compiler
{
	namespace SourceCollection
	{
		// A mistakenly selected drive or project root should not traverse a build tree.
		constexpr int32 MaxFiles = 32768;
		constexpr int32 MaxDirectories = 8192;
		constexpr int64 MaxBytes = 256ll * 1024 * 1024;

		static bool IncludeDirectory(const FString& Path)
		{
			const FString Name = FPaths::GetCleanFilename(Path);
			return !Name.StartsWith(TEXT(".")) && Name != TEXT("Intermediate") && Name != TEXT("Binaries")
				&& Name != TEXT("Saved") && Name != TEXT("DerivedDataCache") && Name != TEXT("node_modules");
		}

		static bool ReadUtf8(const FString& Path, FString& Text)
		{
			TArray<uint8> Bytes;
			if (!FFileHelper::LoadFileToArray(Bytes, *Path) || Bytes.Contains(uint8(0))) { return false; }
			const int32 Bom = Bytes.Num() >= 3 && Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf ? 3 : 0;
			if (Bytes.Num() == Bom) { Text.Reset(); return true; }
			const auto* Data = reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + Bom);
			const int32 Size = Bytes.Num() - Bom;
			const FUTF8ToTCHAR Wide(Data, Size);
			Text = FString(Wide.Length(), Wide.Get());
			const FTCHARToUTF8 Back(*Text);
			return Size == Back.Length() && !FMemory::Memcmp(Data, Back.Get(), Size);
		}
	}

	bool FSourceCollection::IsSource(const FString& File)
	{
		return File.EndsWith(TEXT(".dsks")) || File.EndsWith(TEXT(".dsk")) || File.EndsWith(TEXT(".dskl"))
			|| File.EndsWith(TEXT(".dtr")) || File.EndsWith(TEXT(".dstage")) || File.EndsWith(TEXT(".stage"))
			|| File.EndsWith(TEXT(".cases.json")) || File.EndsWith(TEXT(".loadouts.json")) || File.EndsWith(TEXT(".preview.json"));
	}

	TArray<FString> FSourceCollection::OrderedFiles() const
	{
		TArray<FString> Paths;
		Files.GetKeys(Paths);
		Paths.Sort();
		return Paths;
	}

	FString FSourceCollection::Relative(const FString& Absolute) const
	{
		FString Path = FPaths::ConvertRelativePathToFull(Root, Absolute);
		FPaths::NormalizeFilename(Path);
		if (!FPaths::IsUnderDirectory(Path, Root) || !FPaths::MakePathRelativeTo(Path, *(Root + TEXT("/")))) { return {}; }
		return Path;
	}

	bool FSourceCollection::Read(const FString& Absolute, FString& Text) const
	{
		if (const FString* Value = Files.Find(Relative(Absolute))) { Text = *Value; return true; }
		return false;
	}

	bool FSourceCollection::Scan(const FString& Directory, const TMap<FString, FString>& AbsoluteDrafts)
	{
		using namespace SourceCollection;
		*this = {};
		auto FailScan = [this](const FString& Path, const TCHAR* Code, FString Message)
		{
			Issues.Add(FIssue{ Path, { Code, MoveTemp(Message), {} } });
			return false;
		};
		auto& Disk = FPlatformFileManager::Get().GetPlatformFile();
		Root = FPaths::ConvertRelativePathToFull(Directory);
		FPaths::NormalizeDirectoryName(Root);
		if (Directory.IsEmpty() || !Disk.DirectoryExists(*Root))
		{
			return FailScan(TEXT("."), TEXT("DSK8201"), TEXT("Choose an existing skill source directory."));
		}

		TSet<FString> Unique;
		TArray<FString> Directories{ Root };
		TArray<FString> Sources;
		for (int32 I = 0; I < Directories.Num(); ++I)
		{
			const FString Dir = Directories[I];
			TArray<FString> Children;
			if (!Disk.IterateDirectory(*Dir, [&Children](const TCHAR* Name, bool bIsDirectory)
			{
				if (bIsDirectory ? IncludeDirectory(Name) : IsSource(Name)) { Children.Add(Name); }
				return true;
			}))
			{
				FailScan(Relative(Dir), TEXT("DSK8202"), TEXT("Cannot enumerate this directory."));
				continue;
			}
			Children.Sort();
			for (const auto& Child : Children)
			{
				const FString Key = Relative(Child);
				if (Key.IsEmpty() || Disk.IsSymlink(*Child) == ESymlinkResult::Symlink)
				{
					FailScan(Key, TEXT("DSK8203"), TEXT("Nested file or directory links cannot be audited."));
					continue;
				}
				if (Unique.Contains(Key.ToLower()))
				{
					FailScan(Key, TEXT("DSK8204"), TEXT("Ambiguous path differing only in case."));
					continue;
				}
				Unique.Add(Key.ToLower());
				if (Disk.DirectoryExists(*Child)) { Directories.Add(Child); }
				else { Sources.Add(Key); }
				if (Sources.Num() > MaxFiles || Directories.Num() > MaxDirectories)
				{
					return FailScan(TEXT("."), TEXT("DSK8205"), TEXT("Source scan limit exceeded. Select a narrower root."));
				}
			}
		}
		Sources.Sort();
		int64 Total = 0;
		for (const FString& Key : Sources)
		{
			const FString Path = Root / Key;
			const int64 Size = Disk.FileSize(*Path);
			if (Size < 0 || Size > 16ll * 1024 * 1024)
			{
				FailScan(Key, TEXT("DSK8206"), TEXT("Unreadable source or source larger than 16 MiB."));
				continue;
			}
			if ((Total += Size) > MaxBytes)
			{
				return FailScan(Key, TEXT("DSK8205"), TEXT("Source collection exceeds 256 MiB. Select a narrower root."));
			}
			FString Value;
			if (!ReadUtf8(Path, Value))
			{
				FailScan(Key, TEXT("DSK8207"), TEXT("Source must be readable UTF-8 text without embedded zero bytes."));
				continue;
			}
			Files.Add(Key, MoveTemp(Value));
		}

		for (const auto& Pair : AbsoluteDrafts)
		{
			const FString Key = Relative(Pair.Key);
			if (FString* Source = Files.Find(Key))
			{
				*Source = Pair.Value;
				Drafts.Add(Key);
			}
			else { FailScan(Key, TEXT("DSK8208"), TEXT("An unsaved file is absent from the selected directory.")); }
		}
		return Issues.IsEmpty();
	}
}
