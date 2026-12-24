// Copyright DreamMoon. All Rights Reserved.

#include "DskSkillTransfer.h"
#include "DskPreviewProfile.h"
#include "DskWorkspace.h"
#include "DskLoadouts.h"
#include "DskProductionAudit.h"
#include "DskRouteCases.h"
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
		return Ext == TEXT("dsks") || Ext == TEXT("dsk") || Ext == TEXT("dskl") || Ext == TEXT("dtr") || Ext == TEXT("dstage") || Ext == TEXT("stage");
	}

	// A managed set is one view of its manifest. Moving only the active set would orphan
	// the generated file and could silently drop shared routes or the other weapon's tests.
	static bool ReadSibling(const FString& Path, FString& Text)
	{
		if (!PlainPath(Path)) { return false; }
		const int64 Size = IFileManager::Get().FileSize(*Path);
		if (Size < 0 || Size > 16 * 1024 * 1024) { return false; }
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Path) || Bytes.Contains(uint8(0))) { return false; }
		const int32 Prefix = Bytes.Num() >= 3 && Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf ? 3 : 0;
		const int32 Length = Bytes.Num() - Prefix;
		if (!Length) { Text.Reset(); return true; }
		const FUTF8ToTCHAR Source(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + Prefix), Length);
		Text = FString(Source.Length(), Source.Get());
		const FTCHARToUTF8 Back(*Text);
		return Back.Length() == Length && !FMemory::Memcmp(Bytes.GetData() + Prefix, Back.Get(), Length);
	}

	static bool GatherGroup(const FWorkspace& Doc, TMap<FString, FString>& Snapshot, bool& bManaged, FString& Error)
	{
		using namespace Compiler;
		auto Reject = [&Error](FString Text) { Error = MoveTemp(Text); return false; };
		const FString Marker = TEXT("// DreamSkill.Loadout/1 ");
		TArray<FString> Sets;
		for (const auto& Pair : Snapshot)
		{
			if (!Pair.Key.EndsWith(TEXT(".dsks"))) { continue; }
			Sets.Add(Pair.Key);
			if (Pair.Value.StartsWith(Marker)) { bManaged = true; }
		}

		// Look up owners by their recipe IDs too. A user may have edited away the generated header.
		TArray<FString> Manifests;
		IFileManager::Get().FindFiles(Manifests, *(Doc.Root() / TEXT("*.loadouts.json")), true, false);
		Manifests.Sort();
		TMap<FString, TArray<FString>> Owners;
		for (const auto& Name : Manifests)
		{
			FString Text, Why;
			TSharedPtr<FJsonObject> Root;
			const TSharedPtr<FJsonObject>* Recipes = nullptr;
			if (!ReadSibling(Doc.Root() / Name, Text) || !ParseLoadoutManifest(Text, Root, Why) ||
				!Root || !Root->TryGetObjectField(TEXT("Loadouts"), Recipes) || !Recipes || !*Recipes) { continue; }
			for (const auto& Item : (*Recipes)->Values)
			{
				Owners.FindOrAdd((FString(*Item.Key) + TEXT(".dsks")).ToLower()).Add(Name);
			}
		}
		for (const auto& File : Sets) { bManaged |= Owners.Contains(File.ToLower()); }
		if (!bManaged) { return true; }

		auto Fetch = [&](const FString& Absolute, FString& Text)
		{
			FString Relative = Absolute;
			if (!FPaths::IsUnderDirectory(Absolute, Doc.Root()) ||
				!FPaths::MakePathRelativeTo(Relative, *(Doc.Root() + TEXT("/")))) { return false; }
			if (const auto* Existing = Snapshot.Find(Relative)) { Text = *Existing; return true; }
			if ((!SafeSource(Relative) && !Manifests.Contains(Relative)) || !ReadSibling(Absolute, Text)) { return false; }
			Snapshot.Add(Relative, Text);
			if (Relative.EndsWith(TEXT(".dsks"))) { Sets.AddUnique(Relative); }
			return true;
		};

		TSet<FString> Included;
		for (int32 I = 0; I < Sets.Num(); ++I)
		{
			// Both the planner and the compiler may append to Sets during this iteration.
			const FString File = Sets[I];
			const auto* Candidates = Owners.Find(File.ToLower());
			if (!Candidates && Snapshot.FindChecked(File).StartsWith(Marker))
			{
				return Reject(TEXT("找不到有效的生成清单，请恢复清单并重新生成套装  ") + File);
			}
			if (Candidates && Candidates->Num() != 1)
			{
				return Reject(TEXT("多个清单声明了同名套装，请先消除冲突  ") + File);
			}
			TArray<FIssue> Issues;
			if (Candidates && !Included.Contains((*Candidates)[0]))
			{
				const FString Manifest = (*Candidates)[0];
				Included.Add(Manifest);
				FLoadoutPlan Plan;
				if (!PlanLoadoutsDraft(Doc.Root() / Manifest, Fetch, Plan, Issues))
				{
					return Reject(TEXT("无法迁移套装，请检查生成冲突和依赖  ") + Manifest +
						(Issues.Num() ? TEXT("  ·  ") + Issues[0].Diagnostic.Message : FString()));
				}
				for (const auto& Output : Plan.Outputs)
				{
					if (Output.Status != ELoadoutStatus::Current)
					{
						return Reject(TEXT("请先生成全部套装并确认清单与文件一致  ") + Output.Id);
					}
				}
			}
			FCompiledSet Set;
			Issues.Reset();
			if (!CompileDraft(Doc.Root() / File, Fetch, Set, Issues))
			{
				return Reject(TEXT("套装依赖复编失败  ") + File +
					(Issues.Num() ? TEXT("  ·  ") + Issues[0].Diagnostic.Message : FString()));
			}
			if (File == Doc.EntryFile()) { continue; }
			FDskPreviewProfile Profile;
			FString ProfileText;
			if (!FDskPreviewProfile::Read(Doc.Root() / File, Profile, ProfileText, Error)) { return false; }
			if (!ProfileText.IsEmpty())
			{
				Snapshot.Add(FDskPreviewProfile::Path(File), ProfileText);
				Snapshot.Append(Profile.Ancestors);
			}
			const FString Preset = Sidecar(File);
			if (FPaths::FileExists(Doc.Root() / Preset))
			{
				FBindings Data;
				FString Text, Slot, Action;
				if (!Read(Doc.Root() / File, Data, Error)) { return false; }
				const bool bNamed = Data.State.ToString().Split(TEXT("."), &Slot, &Action);
				const auto* Skill = Set.Slots.Find(FName(*Slot));
				if ((Data.References.Num() && (!bNamed || !Skill || !Skill->FindAction(FName(*Action)))) ||
					!ReadSibling(Doc.Root() / Preset, Text)) { return Reject(TEXT("同组预览资源清单无效  ") + Preset); }
				Snapshot.Add(Preset, Text);
			}
		}

		TArray<FString> Suites;
		IFileManager::Get().FindFiles(Suites, *(Doc.Root() / TEXT("*.cases.json")), true, false);
		Suites.Sort();
		for (const auto& File : Suites)
		{
			FString Text;
			TArray<FString> Ids;
			TArray<FIssue> Issues;
			if (!ReadSibling(Doc.Root() / File, Text) || !ReadRouteCaseSets(File, Text, Ids, Issues))
			{
				return Reject(TEXT("无法确定该回放用例覆盖的技能集，请修正后再迁移  ") + File);
			}
			int32 Hits = 0;
			for (const auto& Id : Ids) { Hits += Sets.Contains(Id + TEXT(".dsks")); }
			if (!Hits) { continue; }
			if (Hits != Ids.Num())
			{
				return Reject(TEXT("用例同时引用组外技能集，请按套装拆分用例后再迁移  ") + File);
			}
			Snapshot.Add(File, MoveTemp(Text));
		}
		return true;
	}

	static bool ValidateGroup(const FWorkspace& Doc, const FString& Stage, const TMap<FString, FString>& Files, FString& Error)
	{
		Compiler::FSourceCollection Copy;
		Copy.Scan(Stage);
		Compiler::FProductionAudit Audit;
		Audit.Run(Copy);
		if (!Audit.Passed())
		{
			const auto* Problem = Audit.Problems.FindByPredicate([](const auto& P) { return !P.bWarning; });
			Error = TEXT("套装迁移副本校验失败");
			if (Problem) { Error += TEXT("  ") + Problem->File + TEXT("  ") + Problem->Message; }
			return false;
		}
		for (const auto& Pair : Files)
		{
			FString Original;
			const auto* Staged = Copy.Files.Find(Pair.Key);
			// Wizard presets are outside the compiler's source set, so check them directly.
			if (Staged ? *Staged != Pair.Value :
				(!Pair.Key.EndsWith(TEXT(".dskbindings.json")) || !ReadSibling(Stage / Pair.Key, Original) || Original != Pair.Value))
			{
				Error = TEXT("暂存文件未写入或内容变化  ") + Pair.Key;
				return false;
			}
			const bool bDraft = Doc.Set().Dependencies.Contains(Pair.Key);
			if (bDraft ? !Doc.MatchesDisk(Pair.Key) :
				(!ReadSibling(Doc.Root() / Pair.Key, Original) || Original != Pair.Value))
			{
				Error = TEXT("迁移过程中源文件已更改，请重新校验  ") + Pair.Key;
				return false;
			}
		}
		return true;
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
		bool bManaged = false;
		if (!GatherGroup(Doc, Snapshot, bManaged, Error)) { return false; }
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
				RoundTrip.References.OrderIndependentCompareEqual(Assets.References) &&
				(!bManaged || ValidateGroup(Doc, Stage, Snapshot, Error)) && Available() && Disk.MoveFile(*Target, *Stage))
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
