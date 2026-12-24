// Copyright DreamMoon. All Rights Reserved.

#include "DskLoadoutPanelModel.h"
#include "DskWorkspace.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace UE::DreamSkill::Editor::Armory
{
	static const TCHAR* Section(EGroup Type)
	{
		if (Type == EGroup::Character) { return TEXT("Characters"); }
		return Type == EGroup::Weapon ? TEXT("Weapons") : TEXT("Loadouts");
	}

	// FJsonObject's map drops duplicate properties. Check before converting to editable rows.
	static bool UniqueKeys(const FString& Source)
	{
		TArray<TSet<FString>> Stack;
		auto Reader = TJsonReaderFactory<>::Create(Source);
		EJsonNotation Token;
		while (Reader->ReadNext(Token))
		{
			if (Token == EJsonNotation::Error) { return false; }
			if (Token == EJsonNotation::ObjectEnd || Token == EJsonNotation::ArrayEnd)
			{
				if (Stack.IsEmpty()) { return false; }
				Stack.Pop();
				continue;
			}
			const FString& Key = Reader->GetIdentifier();
			if (!Stack.IsEmpty() && !Key.IsEmpty())
			{
				bool bDuplicate = false;
				Stack.Last().Add(Key.ToLower(), &bDuplicate);
				if (bDuplicate) { return false; }
			}
			if (Token == EJsonNotation::ObjectStart || Token == EJsonNotation::ArrayStart)
			{
				if (Stack.Num() > 8) { return false; }
				Stack.AddDefaulted();
			}
		}
		return Stack.IsEmpty();
	}

	static bool ReadManifest(const FString& Path, FString& Source, bool& bBom)
	{
		auto& Disk = FPlatformFileManager::Get().GetPlatformFile();
		if (Disk.IsSymlink(*Path) == ESymlinkResult::Symlink || Disk.FileSize(*Path) > 1024 * 1024) { return false; }
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Path)) { return false; }
		bBom = Bytes.Num() >= 3 && Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf;
		const int32 Skip = bBom ? 3 : 0;
		const int32 Length = Bytes.Num() - Skip;
		if (Length <= 0 || Length > 1024 * 1024) { return false; }
		const auto* Data = reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + Skip);
		FUTF8ToTCHAR Decoded(Data, Length);
		Source = FString(Decoded.Length(), Decoded.Get());
		FTCHARToUTF8 Check(*Source);
		return Check.Length() == Length && !FMemory::Memcmp(Data, Check.Get(), Length);
	}

	bool FDraft::Decode(const FString& Source, FString& Error)
	{
		Error = TEXT("仅支持版本 1 的完整套装清单。请检查字段、重复名称和类型，原文件未更改。");
		TSharedPtr<FJsonObject> Root;
		if (!UniqueKeys(Source) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Root)
			|| !Root || Root->Values.Num() != 4 || !Root->HasTypedField<EJson::Number>(TEXT("Version"))
			|| Root->GetNumberField(TEXT("Version")) != 1.) { return false; }
		for (EGroup Group : {EGroup::Character, EGroup::Weapon, EGroup::Loadout})
		{
			const TSharedPtr<FJsonObject>* Items = nullptr;
			if (!Root->TryGetObjectField(Section(Group), Items)) { return false; }
			for (const auto& Pair : (*Items)->Values)
			{
				if (Pair.Key.IsEmpty() || Pair.Value->Type != EJson::Object) { return false; }
				const auto Object = Pair.Value->AsObject();
				const auto Entry = MakeShared<FEntry>();
				Entry->Group = Group;
				Entry->Id = Pair.Key;
				const TCHAR* Bindings = Group == EGroup::Loadout ? TEXT("Overrides") : TEXT("Skills");
				for (const auto& Member : Object->Values)
				{
					const FString& Key = Member.Key;
					if (Key == Bindings && Member.Value->Type == EJson::Object)
					{
						for (const auto& Slot : Member.Value->AsObject()->Values)
						{
							if (Slot.Key.IsEmpty() || Slot.Value->Type != EJson::String) { return false; }
							Entry->Bindings.Add(FBinding{Slot.Key, Slot.Value->AsString()});
						}
					}
					else if (Group == EGroup::Loadout && Key == TEXT("Weapons") && Member.Value->Type == EJson::Array)
					{
						for (const auto& Weapon : Member.Value->AsArray())
						{
							if (Weapon->Type != EJson::String) { return false; }
							Entry->Weapons.Add(Weapon->AsString());
						}
					}
					else if (Member.Value->Type != EJson::String) { return false; }
					else if (Group == EGroup::Character && Key == TEXT("Base")) { Entry->Base = Member.Value->AsString(); }
					else if (Group == EGroup::Loadout && Key == TEXT("Character")) { Entry->Character = Member.Value->AsString(); }
					else if (Group == EGroup::Loadout && Key == TEXT("Tree")) { Entry->Tree = Member.Value->AsString(); }
					else { return false; }
				}
				Entries.Add(Entry);
			}
		}
		Error.Reset();
		return true;
	}

	FString FDraft::Encode() const
	{
		if (!bDirty) { return Original; }
		FString Source;
		auto Writer = TJsonWriterFactory<>::Create(&Source);
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("Version"), 1);
		for (EGroup Group : {EGroup::Character, EGroup::Weapon, EGroup::Loadout})
		{
			Writer->WriteObjectStart(Section(Group));
			for (const auto& Item : Entries)
			{
				if (Item->Group != Group) { continue; }
				Writer->WriteObjectStart(Item->Id);
				if (Group == EGroup::Character) { Writer->WriteValue(TEXT("Base"), Item->Base); }
				if (Group == EGroup::Loadout)
				{
					Writer->WriteValue(TEXT("Character"), Item->Character);
					if (!Item->Tree.IsEmpty()) { Writer->WriteValue(TEXT("Tree"), Item->Tree); }
					Writer->WriteArrayStart(TEXT("Weapons"));
					for (const FString& Id : Item->Weapons) { Writer->WriteValue(Id); }
					Writer->WriteArrayEnd();
				}
				if (!Item->Bindings.IsEmpty() || Group == EGroup::Weapon)
				{
					Writer->WriteObjectStart(Group == EGroup::Loadout ? TEXT("Overrides") : TEXT("Skills"));
					for (const auto& Pair : Item->Bindings) { Writer->WriteValue(Pair.Slot, Pair.Skill); }
					Writer->WriteObjectEnd();
				}
				Writer->WriteObjectEnd();
			}
			Writer->WriteObjectEnd();
		}
		Writer->WriteObjectEnd();
		Writer->Close();
		Source.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
		Source += TEXT("\n");
		if (Original.Contains(TEXT("\r\n"))) { Source.ReplaceInline(TEXT("\n"), TEXT("\r\n")); }
		return Source;
	}

	void FDraft::Changed()
	{
		bDirty = true;
		bReady = false;
		Plan = {};
		Reviewed.Reset();
	}

	TSharedRef<FEntry> FDraft::Add(EGroup Group, const FString& Suggestion)
	{
		auto Entry = MakeShared<FEntry>();
		Entry->Group = Group;
		FString Prefix = Suggestion;
		if (Prefix.IsEmpty())
		{
			Prefix = Group == EGroup::Character ? TEXT("Hero") : Group == EGroup::Weapon ? TEXT("Weapon") : TEXT("Loadout");
		}
		Entry->Id = Prefix;
		for (int32 Number = 2; Entries.ContainsByPredicate([&](const auto& Other)
			{ return Other->Group == Group && Other->Id.Equals(Entry->Id, ESearchCase::IgnoreCase); }); ++Number)
		{
			Entry->Id = Prefix + FString::FromInt(Number);
		}
		Entries.Add(Entry);
		Changed();
		return Entry;
	}

	bool FDraft::Start(const FWorkspace& Doc, FString& Error)
	{
		if (!Doc.Valid() || Doc.Dirty()) { Error = TEXT("请先校验并保存基底技能集。"); return false; }
		FDraft Next;
		Next.Session = Doc.SessionId();
		const FString Base = FPaths::GetBaseFilename(Doc.EntryFile());
		Next.File = Doc.Root() / (Base + TEXT(".loadouts.json"));
		if (FPaths::FileExists(Next.File)) { Error = TEXT("同名清单已存在，请使用「打开清单」。"); return false; }
		const auto Character = Next.Add(EGroup::Character, Doc.Set().Character.IsNone() ? Base + TEXT("Hero") : Doc.Set().Character.ToString());
		Character->Base = Base;
		const auto Loadout = Next.Add(EGroup::Loadout, Base + TEXT("Kit"));
		Loadout->Character = Character->Id;
		*this = MoveTemp(Next);
		Error.Reset();
		return true;
	}

	bool FDraft::Load(const FWorkspace& Doc, const FString& Path, FString& Error)
	{
		FDraft Next;
		Next.File = FPaths::ConvertRelativePathToFull(Path);
		if (Doc.Root().IsEmpty() || !FPaths::IsSamePath(FPaths::GetPath(Next.File), Doc.Root())
			|| !Next.File.EndsWith(TEXT(".loadouts.json"), ESearchCase::CaseSensitive)
			|| !ReadManifest(Next.File, Next.Original, Next.bBom))
		{
			Error = TEXT("请选择同目录下有效的 UTF-8 套装清单，最大 1 MiB。");
			return false;
		}
		if (!Next.Decode(Next.Original, Error)) { return false; }
		Next.Session = Doc.SessionId();
		Next.bExisting = true;
		*this = MoveTemp(Next);
		return true;
	}

	bool FDraft::Unmodified() const
	{
		if (!bExisting) { return !FPaths::FileExists(File); }
		FString Disk;
		bool bPrefix = false;
		return ReadManifest(File, Disk, bPrefix) && bPrefix == bBom && Disk.Equals(Original, ESearchCase::CaseSensitive);
	}

	bool FDraft::Current(const FWorkspace& Doc, FString& Error) const
	{
		if (File.IsEmpty() || Session != Doc.SessionId()) { Error = TEXT("当前技能集已切换，请重新打开清单。"); return false; }
		if (Doc.Dirty() || !Doc.Valid()) { Error = TEXT("请先校验并保存技能源码。"); return false; }
		for (const auto& Relative : Doc.Files())
		{
			if (!Doc.MatchesDisk(Relative)) { Error = TEXT("磁盘源码已变更，请重新打开技能集  ·  ") + Relative; return false; }
		}
		if (!Unmodified()) { Error = TEXT("清单已被其他操作修改，请重新打开清单。"); return false; }
		return true;
	}
}
