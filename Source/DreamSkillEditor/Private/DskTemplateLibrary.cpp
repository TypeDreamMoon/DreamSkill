// Copyright DreamMoon. All Rights Reserved.

#include "DskTemplateLibrary.h"

#include "DreamSkillAnimPlan.h"
#include "DreamSkillCompiler.h"
#include "DreamSkillParser.h"
#include "DskPublish.h"
#include "Dom/JsonObject.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace UE::DreamSkill::Editor::Templates
{
	static bool Identifier(const FString& Id)
	{
		TArray<Lang::FToken> Tokens;
		TArray<Lang::FDiagnostic> Diagnostics;
		return !Id.IsEmpty() && Id.Len() <= 64 && !Id.Equals(TEXT("None"), ESearchCase::IgnoreCase)
			&& FPaths::ValidatePath(Id) && Lang::Tokenize(Id, Tokens, Diagnostics) && Tokens.Num() == 2
			&& Tokens[0].Is(Lang::ETokenKind::Identifier) && Tokens[0].Span.Length == Id.Len();
	}

	static bool Linked(const FString& Path)
	{
		return FPlatformFileManager::Get().GetPlatformFile().IsSymlink(*Path) == ESymlinkResult::Symlink;
	}

	static bool ReadManifest(const FString& Path, FTemplate& Item)
	{
		const FString Folder = FPaths::GetPath(Path);
		FString Text;
		TSharedPtr<FJsonObject> Json;
		int32 Version = 0;
		if (FPaths::GetCleanFilename(Path) != TEXT("Template.json") || Linked(FPaths::GetPath(Folder))
			|| Linked(Folder) || Linked(Path) || !FFileHelper::LoadFileToString(Text, *Path)
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json
			|| !Json->TryGetNumberField(TEXT("Version"), Version) || Version != 1
			|| !Json->TryGetStringField(TEXT("Id"), Item.Id) || !Identifier(Item.Id)
			|| !Json->TryGetStringField(TEXT("SetId"), Item.SetId) || !Identifier(Item.SetId)
			|| !Json->TryGetStringField(TEXT("SkillId"), Item.SkillId) || !Identifier(Item.SkillId)
			|| Item.SkillId.Equals(Item.SetId, ESearchCase::IgnoreCase)
			|| !Json->TryGetStringField(TEXT("Title"), Item.Title) || Item.Title.TrimStartAndEnd().IsEmpty()
			|| !Json->TryGetStringField(TEXT("Category"), Item.Category) || Item.Category.TrimStartAndEnd().IsEmpty()
			|| !Json->TryGetStringField(TEXT("Description"), Item.Description) || Item.Description.TrimStartAndEnd().IsEmpty()
			|| !Json->TryGetStringArrayField(TEXT("Tags"), Item.Tags)
			|| !Json->TryGetStringArrayField(TEXT("Requires"), Item.Requires)) { return false; }
		for (const FString& Name : Item.Requires)
		{
			if (!Identifier(Name)) { return false; }
			const auto Plugin = IPluginManager::Get().FindPlugin(Name);
			if (!Plugin || !Plugin->IsEnabled()) { Item.Missing.AddUnique(Name); }
		}
		Item.Manifest = Path;
		return true;
	}

	bool FTemplate::Matches(const FString& Query) const
	{
		TArray<FString> Terms;
		Query.ParseIntoArrayWS(Terms);
		const FString Fields = Id + TEXT(" ") + Title + TEXT(" ") + Category + TEXT(" ") + Description
			+ TEXT(" ") + SetId + TEXT(" ") + SkillId + TEXT(" ") + FString::Join(Tags, TEXT(" "))
			+ TEXT(" ") + FString::Join(Requires, TEXT(" "));
		for (const FString& Term : Terms)
		{
			if (!Fields.Contains(Term, ESearchCase::IgnoreCase)) { return false; }
		}
		return true;
	}

	void Discover(TArray<FTemplate>& Out, TArray<FString>& Errors, const FString& ProjectRoot)
	{
		Out.Reset();
		Errors.Reset();
		TSet<FString> Seen;
		auto Scan = [&](const FString& Root, bool bProject)
		{
			if (Linked(Root)) { Errors.Add(TEXT("模板目录不接受链接  ") + Root); return; }
			TArray<FString> Folders;
			IFileManager::Get().FindFiles(Folders, *(Root / TEXT("*")), false, true);
			Folders.Sort();
			for (const FString& Folder : Folders)
			{
				const FString Path = Root / Folder / TEXT("Template.json");
				if (!FPaths::FileExists(Path)) { continue; }
				FTemplate Item;
				if (!ReadManifest(Path, Item)) { Errors.Add(TEXT("请检查 v1 模板清单和路径  ") + Path); continue; }
				if (Seen.Contains(Item.Id)) { Errors.Add(TEXT("模板标识重复  ") + Item.Id + TEXT("  ") + Path); continue; }
				Seen.Add(Item.Id);
				Item.bProject = bProject;
				Out.Add(MoveTemp(Item));
			}
		};
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (Plugin) { Scan(FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir() / TEXT("Resources/Templates")), false); }
		Scan(FPaths::ConvertRelativePathToFull(ProjectRoot.IsEmpty()
			? FPaths::ProjectDir() / TEXT("DreamSource/SkillTemplates") : ProjectRoot), true);
	}

	// Only replace document declarations and the corresponding slot values. The same spelling can
	// occur in a string, a handler, an unrelated action ID or an input name. Those stay unchanged.
	static bool RenameDocument(const FTemplate& Item, const FOptions& Options, bool bSet, FString& Source, FString& Error)
	{
		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Diagnostics;
		if (!Lang::Parse(Source, Doc, Diagnostics))
		{
			Error = Diagnostics.IsEmpty() ? TEXT("无法解析模板源码。") : Diagnostics[0].Code + TEXT("  ") + Diagnostics[0].Message;
			return false;
		}
		auto Replace = [&](Lang::FSpan Site, const FString& Value)
		{
			Source.RemoveAt(Site.Offset, Site.Length, EAllowShrinking::No);
			Source.InsertAt(Site.Offset, Value);
		};
		const auto& Root = Doc.Nodes[Doc.Root];
		if (!Root.Name.Equals(bSet ? Item.SetId : Item.SkillId, ESearchCase::CaseSensitive))
		{
			Error = TEXT("模板清单与声明名称不一致  ") + Root.Name;
			return false;
		}
		if (bSet)
		{
			for (int32 I = Doc.Nodes.Num() - 1; I >= 0; --I)
			{
				const auto& Field = Doc.Nodes[I];
				if (Field.Kind == Lang::ENodeKind::Field && Doc.Nodes[Field.Parent].Name == TEXT("Skills")
					&& Doc.Slice(Field.ValueSpan).Equals(Item.SkillId, ESearchCase::CaseSensitive))
				{
					Replace(Field.ValueSpan, Options.SkillId);
				}
			}
		}
		Replace(Root.NameSpan, bSet ? Options.SetId : Options.SkillId);
		return true;
	}

	static bool WritableDestination(const FString& Folder, FString& Error)
	{
		for (FString Dir = Folder; !Dir.IsEmpty(); )
		{
			if (Linked(Dir) || FPaths::FileExists(Dir) || (Dir == Folder && FPaths::DirectoryExists(Dir)))
			{
				Error = TEXT("不能使用已有的目标、文件或链接  ") + Dir;
				return false;
			}
			FString Parent = FPaths::GetPath(Dir);
			if (Parent == Dir) { break; }
			Dir = MoveTemp(Parent);
		}
		return true;
	}

	static bool Compile(const FTemplate& Item, const FOptions& Options, FPreview& Draft, FString& Error)
	{
		Error.Reset();
		FTemplate Current;
		if (!ReadManifest(Item.Manifest, Current) || Current.Id != Item.Id || Current.SetId != Item.SetId || Current.SkillId != Item.SkillId)
		{
			Error = TEXT("模板已变化，请重新加载  ") + Item.Manifest;
			return false;
		}
		if (!Current.Missing.IsEmpty())
		{
			Error = TEXT("请先启用插件  ") + FString::Join(Current.Missing, TEXT("、"));
			return false;
		}
		if (!Identifier(Options.SetId) || !Identifier(Options.SkillId) || Options.SetId.Equals(Options.SkillId, ESearchCase::IgnoreCase))
		{
			Error = TEXT("请填写两个不同的标识。可用字母、汉字、下划线和非首位数字，最多 64 个字符，不能使用保留名称。");
			return false;
		}
		FString Parent = Options.ParentFolder;
		FPaths::NormalizeDirectoryName(Parent);
		if (Parent.IsEmpty() || FPaths::IsRelative(Parent) || !FPaths::ValidatePath(Parent)
#if PLATFORM_WINDOWS
			|| (Parent.Len() < 3 || Parent[1] != ':' || Parent[2] != '/')
#endif
			|| (Parent + TEXT("/")).Contains(TEXT("/../")) || (Parent + TEXT("/")).Contains(TEXT("/./")))
		{
			Error = TEXT("请选择绝对父目录，不可包含相对路径。");
			return false;
		}
		const FString Folder = FPaths::ConvertRelativePathToFull(Parent / Options.SetId);
		if (!WritableDestination(Folder, Error)) { return false; }
		Draft.SetPath = Folder / (Options.SetId + TEXT(".dsks"));
		const FString TemplateRoot = FPaths::GetPath(Current.Manifest);
		const FString Skill = Options.SkillId + TEXT(".dsk");
		// The compiler requests each reachable source once. No fall-through to disk at the output path.
		auto Read = [&](const FString& Path, FString& Source)
		{
			const FString Name = FPaths::GetCleanFilename(Path);
			const FString Ext = FPaths::GetExtension(Name);
			const bool bSet = Path == Draft.SetPath;
			const bool bSkill = Name == Skill;
			if (FPaths::GetPath(Path) != Folder || !Identifier(FPaths::GetBaseFilename(Name))
				|| !(Ext == TEXT("dsks") || Ext == TEXT("dsk") || Ext == TEXT("dskl") || Ext == TEXT("dtr")
					|| Ext == TEXT("dstage") || Ext == TEXT("stage")))
			{
				Error = TEXT("模板只支持同一目录内的技能源码  ") + Name;
				return false;
			}
			const FString File = TemplateRoot / (bSet ? Current.SetId + TEXT(".dsks") : bSkill ? Current.SkillId + TEXT(".dsk") : Name);
			if (Linked(File) || !FFileHelper::LoadFileToString(Source, *File))
			{
				Error = TEXT("无法安全读取模板源码  ") + File;
				return false;
			}
			if ((bSet || bSkill) && !RenameDocument(Current, Options, bSet, Source, Error)) { return false; }
			Draft.Sources.Add(Name, Source);
			return true;
		};
		Compiler::FCompiledSet Result;
		TArray<Compiler::FIssue> Issues;
		UDreamSkillSet* Set = nullptr;
		if (!Compiler::CompileDraft(Draft.SetPath, Read, Result, Issues)
			|| !Compiler::PublishSet(Result, TEXT("/Game/DreamSkillPreview"), false, Set, Issues))
		{
			if (Error.IsEmpty())
			{
				Error = Issues.IsEmpty() ? TEXT("模板预校验失败。") : FPaths::GetCleanFilename(Issues[0].File) + TEXT("  ")
					+ Issues[0].Diagnostic.Code + TEXT("  ") + Issues[0].Diagnostic.Message;
			}
			return false;
		}
		Draft.Bindings = Result.DeferredBindings;
		for (const auto& Pair : Result.Slots)
		{
			const auto& Definition = Pair.Value;
			for (const auto& Action : Definition.Actions)
			{
				FDreamSkillAnimPlanData Plan;
				if (!FDreamSkillAnimPlan::Build(*Set, Action, Plan, Error)) { return false; }
				if (Definition.SkillId == FName(*Options.SkillId) && Action.Id == Definition.Entry)
				{
					if (!Draft.State.IsNone()) { Error = TEXT("主技能只能绑定到一个槽位。"); return false; }
					Draft.State = FName(*(Pair.Key.ToString() + TEXT(".") + Action.Id.ToString()));
					Draft.Action = Action;
					Draft.Plan = MoveTemp(Plan);
				}
			}
		}
		if (Draft.State.IsNone()) { Error = TEXT("模板中找不到主技能的入口动作。"); return false; }
		return true;
	}

	bool Preview(const FTemplate& Item, const FOptions& Options, FPreview& Out, FString& Error)
	{
		FPreview Draft;
		if (!Compile(Item, Options, Draft, Error)) { return false; }
		Out = MoveTemp(Draft);
		return true;
	}

	static bool SameDraft(const FPreview& A, const FPreview& B)
	{
		if (!A.SetPath.Equals(B.SetPath, ESearchCase::CaseSensitive) || A.Sources.Num() != B.Sources.Num()) { return false; }
		for (const auto& Pair : A.Sources)
		{
			const FString* Other = B.Sources.Find(Pair.Key);
			if (!Other || !Pair.Value.Equals(*Other, ESearchCase::CaseSensitive)) { return false; }
		}
		return true;
	}

	bool Create(const FTemplate& Item, const FOptions& Options, FPreview& Out, FString& Error, const FPreview* Reviewed)
	{
		FPreview Draft;
		if (!Compile(Item, Options, Draft, Error)) { return false; }
		if (Reviewed && !SameDraft(*Reviewed, Draft))
		{
			Error = TEXT("预览后模板或目标已变化，请重新预览。");
			return false;
		}
		const FString Folder = FPaths::GetPath(Draft.SetPath);
		const FString Parent = FPaths::GetPath(Folder);
		const FString Temp = Parent / (TEXT(".dsk-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
		IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
		if (!Disk.CreateDirectoryTree(*Parent) || !WritableDestination(Temp, Error) || !Disk.CreateDirectory(*Temp))
		{
			Error = TEXT("无法创建模板暂存目录  ") + Temp;
			return false;
		}
		// Stage and read back the complete snapshot before exposing the set via a single sibling rename.
		TArray<FString> Written;
		for (const auto& Pair : Draft.Sources)
		{
			const FString File = Temp / Pair.Key;
			FString Actual;
			if (!FFileHelper::SaveStringToFile(Pair.Value, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
				&IFileManager::Get(), FILEWRITE_NoReplaceExisting))
			{
				Error = TEXT("无法写入暂存文件  ") + File;
				break;
			}
			Written.Add(File);
			if (!FFileHelper::LoadFileToString(Actual, *File) || !Actual.Equals(Pair.Value, ESearchCase::CaseSensitive))
			{
				Error = TEXT("暂存文件校验失败  ") + File;
				break;
			}
		}
		if (Error.IsEmpty() && WritableDestination(Folder, Error) && Disk.MoveFile(*Folder, *Temp))
		{
			Out = MoveTemp(Draft);
			return true;
		}
		if (Error.IsEmpty()) { Error = TEXT("无法创建目标目录，请检查重名或权限  ") + Folder; }
		for (const FString& File : Written)
		{
			FString Actual;
			if (!Linked(Temp) && !Linked(File) && FFileHelper::LoadFileToString(Actual, *File)
				&& Actual.Equals(Draft.Sources.FindChecked(FPaths::GetCleanFilename(File)), ESearchCase::CaseSensitive)) { Disk.DeleteFile(*File); }
		}
		if (!Disk.DeleteDirectory(*Temp)) { Error += TEXT("\n请检查保留的暂存目录  ") + Temp; }
		return false;
	}
}
