// Copyright DreamMoon. All Rights Reserved.

#include "DskWorkspace.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Editor
{
	bool FWorkspace::Read(const FString& Path, FBuffer& Out)
	{
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Path)) { return false; }
		Out.bBom = Bytes.Num() >= 3 && Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf;
		const int32 Prefix = Out.bBom ? 3 : 0;
		const int32 Length = Bytes.Num() - Prefix;
		if (Length > 0)
		{
			const auto* Raw = reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + Prefix);
			const FUTF8ToTCHAR Source(Raw, Length);
			Out.Saved = FString(Source.Length(), Source.Get());
			const FTCHARToUTF8 Encoded(*Out.Saved);
			if (Encoded.Length() != Length || FMemory::Memcmp(Raw, Encoded.Get(), Length)) { return false; }
		}
		Out.Draft = Out.Saved;
		return true;
	}

	bool FWorkspace::Open(const FString& SetPath, FString& Error)
	{
		Error.Reset();
		const FString Full = FPaths::ConvertRelativePathToFull(SetPath);
		FBuffer Initial;
		if (!Full.EndsWith(TEXT(".dsks")) || !Read(Full, Initial))
		{
			Error = TEXT("Choose a readable UTF-8 .dsks file.");
			return false;
		}
		*this = FWorkspace();
		Folder = FPaths::GetPath(Full);
		Entry = Active = FPaths::GetCleanFilename(Full);
		Buffers.Add(Entry, MoveTemp(Initial));
		Validate(); // Invalid source must remain editable.
		return true;
	}

	bool FWorkspace::Resolve(const FString& Path, FString& Out)
	{
		FString Relative = Path;
		if (!FPaths::IsUnderDirectory(Path, Folder) || !FPaths::MakePathRelativeTo(Relative, *(Folder + TEXT("/")))) { return false; }
		if (!Buffers.Contains(Relative))
		{
			FBuffer Source;
			if (!Read(Path, Source)) { return false; }
			Buffers.Add(Relative, MoveTemp(Source));
		}
		Out = Buffers.FindChecked(Relative).Draft;
		return true;
	}

	bool FWorkspace::Validate()
	{
		bValid = !Entry.IsEmpty() && Compiler::CompileDraft(Folder / Entry, [this](const FString& Path, FString& Out)
		{
			return Resolve(Path, Out);
		}, Result, Issues);
		if (!bValid) { Result = {}; }
		for (auto& Issue : Issues)
		{
			if (!FPaths::IsRelative(Issue.File)) { FPaths::MakePathRelativeTo(Issue.File, *(Folder + TEXT("/"))); }
		}
		return bValid;
	}

	bool FWorkspace::Save(FString& Error)
	{
		Error.Reset();
		if (!Dirty(Active)) { return true; }
		FBuffer& Source = Buffers.FindChecked(Active);
		const FString Path = Folder / Active;
		IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
		const FString Temp = Path + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString Original = Temp + TEXT(".bak");
		TArray64<uint8> Bytes;
		if (Source.bBom) { Bytes.Append({ 0xef, 0xbb, 0xbf }); }
		const FTCHARToUTF8 Encoded(*Source.Draft);
		Bytes.Append(reinterpret_cast<const uint8*>(Encoded.Get()), Encoded.Length());
		if (Disk.IsReadOnly(*Path) || !FFileHelper::SaveArrayToFile(Bytes, *Temp, &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
		{
			Error = TEXT("Cannot write beside ") + Path;
			return false;
		}
		FBuffer Previous;
		if (!Read(Path, Previous) || !Source.Saved.Equals(Previous.Saved, ESearchCase::CaseSensitive) || Source.bBom != Previous.bBom)
		{
			Disk.DeleteFile(*Temp);
			Error = TEXT("File changed outside the workspace. Draft kept. Copy your edits before reopening.");
			return false;
		}
		// Keep the original until the new file is in place. Never use a delete-before-move overwrite.
		const bool bBackedUp = Disk.MoveFile(*Original, *Path);
		if (!bBackedUp || !Disk.MoveFile(*Path, *Temp))
		{
			Error = TEXT("Could not replace ") + Path;
			if (bBackedUp && !Disk.MoveFile(*Path, *Original)) { Error += TEXT(". Original retained at ") + Original; }
			Disk.DeleteFile(*Temp);
			return false;
		}
		LastTyped = 0;
		Source.Saved = Source.Draft;
		if (!Disk.DeleteFile(*Original)) { Error = TEXT("Saved. Backup retained at ") + Original; }
		return true;
	}

	bool FWorkspace::Dirty(const FString& File) const
	{
		const auto* Buffer = Buffers.Find(File);
		return Buffer && !Buffer->Draft.Equals(Buffer->Saved, ESearchCase::CaseSensitive);
	}

	bool FWorkspace::Dirty() const
	{
		for (const auto& Pair : Buffers) { if (Dirty(Pair.Key)) { return true; } }
		return false;
	}

	TArray<FString> FWorkspace::Files() const
	{
		TArray<FString> Names;
		Buffers.GetKeys(Names);
		Names.Sort();
		return Names;
	}

	const FString& FWorkspace::Text() const
	{
		static const FString Empty;
		return Active.IsEmpty() ? Empty : Buffers.FindChecked(Active).Draft;
	}

	FString FWorkspace::Draft(const FString& File) const
	{
		const FBuffer* Buffer = Buffers.Find(File);
		return Buffer ? Buffer->Draft : FString();
	}

	bool FWorkspace::MatchesDisk(const FString& File) const
	{
		const FBuffer* Buffer = Buffers.Find(File);
		FBuffer Disk;
		return Buffer && Read(Folder / File, Disk) && Buffer->bBom == Disk.bBom
			&& Disk.Saved.Equals(Buffer->Saved, ESearchCase::CaseSensitive);
	}

	bool FWorkspace::ApplyDraft(const FString& File, FString Value, FString& Error, TFunction<bool(const FWorkspace&)> Check)
	{
		Error.Reset();
		const FString Key = File; // File may refer to the old compiled source map.
		if (!Valid() || !Buffers.Contains(Key))
		{
			Error = TEXT("请先校验当前技能集并选择有效的源文件。");
			return false;
		}
		if (Buffers[Key].Draft.Equals(Value, ESearchCase::CaseSensitive)) { return !Check || Check(*this); }
		// Resolve any new dependencies in isolation. A failed structured edit must leave
		// the current buffer, selection, diagnostics and both history stacks untouched.
		FWorkspace Candidate;
		Candidate.Folder = Folder;
		Candidate.Entry = Entry;
		Candidate.Active = Key;
		Candidate.Buffers = Buffers;
		Candidate.Buffers[Key].Draft = MoveTemp(Value);
		if (!Candidate.Validate())
		{
			Error = Candidate.Issues.Num() ? Candidate.Issues[0].Diagnostic.Message : TEXT("草稿校验失败。");
			return false;
		}
		if (Check && !Check(Candidate)) { return false; }
		FString Before = MoveTemp(Buffers[Key].Draft);
		Buffers = MoveTemp(Candidate.Buffers);
		Result = MoveTemp(Candidate.Result);
		Issues = MoveTemp(Candidate.Issues);
		Select(Key);
		Record(Key, MoveTemp(Before), false);
		return true;
	}

	bool FWorkspace::Select(const FString& Relative)
	{
		if (!Buffers.Contains(Relative)) { return false; }
		Active = Relative;
		LastTyped = 0;
		return true;
	}

	void FWorkspace::Record(const FString& File, FString Before, bool bTyping)
	{
		const double Now = FPlatformTime::Seconds();
		if (bTyping && LastTyped > 0 && Now - LastTyped < 0.6 && !Past.IsEmpty() && Past.Last().File == File)
		{
			Past.Last().After = Text();
		}
		else
		{
			if (Past.Num() >= 128) { Past.RemoveAt(0); }
			Past.Add(FChange{ File, MoveTemp(Before), Text() });
		}
		LastTyped = bTyping ? Now : 0;
		Future.Reset();
	}

	void FWorkspace::Edit(FString Value, bool bTyping)
	{
		if (Active.IsEmpty()) { return; }
		auto& Draft = Buffers.FindChecked(Active).Draft;
		// Slate supplies LF. Keep the original endings of the unedited prefix and suffix,
		// even when a pasted or imported document mixes CRLF and LF.
		Value.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
		Value.ReplaceInline(TEXT("\r"), TEXT("\n"));
		if (Draft.Contains(TEXT("\r")))
		{
			FString Plain;
			TArray<int32> OriginalOffsets;
			for (int32 I = 0; I < Draft.Len(); ++I)
			{
				OriginalOffsets.Add(I);
				Plain.AppendChar(Draft[I] == '\r' ? '\n' : Draft[I]);
				if (Draft[I] == '\r' && I + 1 < Draft.Len() && Draft[I + 1] == '\n') { ++I; }
			}
			OriginalOffsets.Add(Draft.Len());
			int32 First = 0, OldEnd = Plain.Len(), NewEnd = Value.Len();
			while (First < OldEnd && First < NewEnd && Plain[First] == Value[First]) { ++First; }
			while (First < OldEnd && First < NewEnd && Plain[OldEnd - 1] == Value[NewEnd - 1]) { --OldEnd; --NewEnd; }
			FString Insert = Value.Mid(First, NewEnd - First);
			Insert.ReplaceInline(TEXT("\n"), Draft.Contains(TEXT("\r\n")) ? TEXT("\r\n") : TEXT("\r"));
			Value = Draft.Left(OriginalOffsets[First]) + Insert + Draft.Mid(OriginalOffsets[OldEnd]);
		}
		if (Value.Equals(Draft, ESearchCase::CaseSensitive)) { return; }
		FString Before = MoveTemp(Draft);
		Draft = MoveTemp(Value);
		Record(Active, MoveTemp(Before), bTyping);
		Validate();
	}

	bool FWorkspace::Undo(bool bRedo)
	{
		auto& From = bRedo ? Future : Past;
		if (From.IsEmpty()) { return false; }
		FChange Change = From.Pop();
		Select(Change.File);
		Buffers.FindChecked(Active).Draft = bRedo ? Change.After : Change.Before;
		(bRedo ? Past : Future).Add(MoveTemp(Change));
		Validate();
		return true;
	}

	TArray<FName> FWorkspace::States() const
	{
		TArray<FName> Names;
		for (const auto& Pair : Result.Slots)
		{
			for (const auto& Action : Pair.Value.Actions)
			{
				Names.Add(FName(*(Pair.Key.ToString() + TEXT(".") + Action.Id.ToString())));
			}
		}
		Names.Sort(FNameLexicalLess());
		return Names;
	}

	const FDreamSkillAction* FWorkspace::FindAction(FName State) const
	{
		FString Slot, Id;
		if (!State.ToString().Split(TEXT("."), &Slot, &Id)) { return nullptr; }
		const auto* Skill = Result.Slots.Find(FName(*Slot));
		return Skill ? Skill->FindAction(FName(*Id)) : nullptr;
	}
}
