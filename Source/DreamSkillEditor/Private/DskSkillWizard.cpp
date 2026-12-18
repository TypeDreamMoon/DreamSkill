// Copyright DreamMoon. All Rights Reserved.

#include "DskSkillWizard.h"
#include "DreamSkillAnimPlan.h"
#include "DskSlate.h"
#include "DskWorkspace.h"
#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "IDesktopPlatform.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/SWindow.h"

namespace UE::DreamSkill::Editor::Wizard
{
	static bool Identifier(const FString& Value)
	{
		TArray<Lang::FToken> Tokens;
		TArray<Lang::FDiagnostic> Diagnostics;
		return !Value.IsEmpty() && Value.Len() <= 64 && !Value.Equals(TEXT("None"), ESearchCase::IgnoreCase)
			&& FPaths::ValidatePath(Value) && Lang::Tokenize(Value, Tokens, Diagnostics)
			&& Tokens.Num() == 2 && Tokens[0].Is(Lang::ETokenKind::Identifier);
	}

	static FString SkillText(const FOptions& Options)
	{
		const FString& Id = Options.SkillId;
		const int32 Duration = Options.DurationMs;
		const FString Arms = Options.bLayered ? FString::Printf(
			TEXT("                %dms play AS_%s_Right on RightArm sync Normalized\n")
			TEXT("                %dms play AS_%s_Left on LeftArm sync Normalized\n"), Duration / 10, *Id, Duration / 5, *Id) : FString();
		return FString::Printf(TEXT(R"DSK(Skill %s
{
    Name = "%s"
    Ability = GA_DreamSkill
    Entry = Cast

    Hit Strike {
        Shape = Sphere
        Socket = hand_r
        Radius = %dcm
        Samples = 4
        Filter = Enemy
        Policy = OncePerTarget
        Effect = GE_Damage
        Power = Caster.Attack
    }

    Action Cast {
        Duration = %dms
        Markers { Impact = %dms }
        Timeline {
            anim
                0ms play AS_%s on Body master
%s            hit
                @Impact..%dms detect Strike
            cancel
                %dms..%dms window Evade
        }
        Transitions { Finish -> End on Completed }
    }
}
)DSK"), *Id, Options.DisplayName.IsEmpty() ? *Id : *Options.DisplayName, Options.RadiusCm,
			Duration, Duration / 3, *Id, *Arms, Duration / 2, Duration * 2 / 3, Duration);
	}

	// Insert before the closing brace. Keep all original characters, including inline comments.
	static void InsertBlock(FString& Source, int32 Close, int32 Depth, FString Lines)
	{
		const FString Newline = Source.Contains(TEXT("\r\n")) ? TEXT("\r\n") : Source.Contains(TEXT("\n")) ? TEXT("\n") : TEXT("\r");
		const FString Indent = FString::ChrN(Depth * 4, ' ');
		int32 Start = Close;
		while (Start && (Source[Start - 1] == ' ' || Source[Start - 1] == '\t')) { --Start; }
		const bool bInline = Start && Source[Start - 1] != '\r' && Source[Start - 1] != '\n';
		Lines.ReplaceInline(TEXT("\n"), *(Newline + Indent));
		Source.InsertAt(bInline ? Close : Start, (bInline ? Newline : FString()) + Indent + Lines + Newline
			+ (bInline ? Indent.LeftChop(4) : FString()));
	}

	static bool ExtendSet(FString& Source, const FOptions& Options, const Compiler::FCompiledSet& Existing, const FString& NewTree)
	{
		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Diagnostics;
		if (!Lang::Parse(Source, Doc, Diagnostics)) { return false; }
		const auto& Root = Doc.Nodes[Doc.Root];
		auto Group = [&](const Lang::FNode& Parent, const TCHAR* Key) -> const Lang::FNode*
		{
			for (int32 Index : Parent.Children)
			{
				const auto& Node = Doc.Nodes[Index];
				if (Node.Kind == Lang::ENodeKind::Group && Node.Name == Key) { return &Node; }
			}
			return nullptr;
		};
		// Group edits by containing block and splice backwards so earlier spans stay valid.
		TMap<int32, TArray<FString>> Edits;
		auto Append = [&](const Lang::FNode& Parent, const TCHAR* Key, FString Rows)
		{
			if (const auto* Block = Group(Parent, Key))
			{
				Edits.FindOrAdd(Block->Span.End() - 1).Add(MoveTemp(Rows));
			}
			else
			{
				Rows.ReplaceInline(TEXT("\n"), TEXT("\n    "));
				Edits.FindOrAdd(Parent.Span.End() - 1).Add(FString(Key) + TEXT(" {\n    ") + Rows + TEXT("\n}"));
			}
		};
		if (!NewTree.IsEmpty())
		{
			Edits.FindOrAdd(Root.Span.End() - 1).Add(TEXT("Tree = \"") + NewTree + TEXT("\""));
		}
		const FString& Id = Options.SkillId;
		Append(Root, TEXT("Skills"), Id + TEXT(" = ") + Id);
		Append(Root, TEXT("Inputs"), TEXT("IA_") + Id + TEXT(" = Input.") + Id);
		TArray<FString> Channels;
		if (!Existing.Channels.Contains(TEXT("Body"))) { Channels.Add(TEXT("Body = Slot(FullBody, Group = Main, Mask = All)")); }
		if (Options.bLayered && !Existing.Channels.Contains(TEXT("RightArm"))) { Channels.Add(TEXT("RightArm = Slot(ArmRight, Group = ArmR, Mask = RightChain)")); }
		if (Options.bLayered && !Existing.Channels.Contains(TEXT("LeftArm"))) { Channels.Add(TEXT("LeftArm = Slot(ArmLeft, Group = ArmL, Mask = LeftChain)")); }
		if (!Channels.IsEmpty())
		{
			if (const auto* Anim = Group(Root, TEXT("Animation"))) { Append(*Anim, TEXT("Channels"), FString::Join(Channels, TEXT("\n"))); }
			else { Append(Root, TEXT("Animation"), TEXT("Channels {\n    ") + FString::Join(Channels, TEXT("\n    ")) + TEXT("\n}")); }
		}
		Edits.KeySort(TGreater<int32>());
		for (const auto& Edit : Edits)
		{
			const auto* Block = Doc.Nodes.FindByPredicate([&](const Lang::FNode& Node) { return Node.Span.End() - 1 == Edit.Key; });
			if (!Block || Source[Edit.Key] != '}') { return false; }
			InsertBlock(Source, Edit.Key, Block->Depth + 1, FString::Join(Edit.Value, TEXT("\n")));
		}
		return true;
	}

	static bool ExtendTree(FString& Source, const FString& Id)
	{
		// The parsed grammar has exactly two nested blocks. Skip braces in strings and comments.
		TArray<Lang::FToken> Tokens;
		TArray<Lang::FDiagnostic> Diagnostics;
		if (!Lang::Tokenize(Source, Tokens, Diagnostics)) { return false; }
		for (const auto& Token : Tokens)
		{
			if (Token.Is(Lang::ETokenKind::Symbol) && Token.Text == TEXT("}"))
			{
				InsertBlock(Source, Token.Span.Offset, 2, TEXT("Start_") + Id + TEXT(" from Idle -> ") + Id + TEXT(".Cast on Input.") + Id);
				return true;
			}
		}
		return false;
	}

	struct FChange
	{
		FString File, Source, Temp, Backup;
		TArray<uint8> Before, After;
		bool bExisting = false, bInstalled = false;

		FChange(FString InFile, FString InSource) : File(MoveTemp(InFile)), Source(MoveTemp(InSource)) {}

		static void Encode(const FString& Text, bool bBom, TArray<uint8>& Bytes)
		{
			if (bBom) { Bytes.Append({ 0xef, 0xbb, 0xbf }); }
			const FTCHARToUTF8 Encoded(*Text);
			Bytes.Append(reinterpret_cast<const uint8*>(Encoded.Get()), Encoded.Length());
		}
	};

	static bool SameBytes(const FString& File, const TArray<uint8>& Expected)
	{
		TArray<uint8> Actual;
		return FFileHelper::LoadFileToArray(Actual, *File) && Actual == Expected;
	}

	static bool SafePath(const FString& Folder, const FString& Path)
	{
		IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
		if (!FPaths::IsUnderDirectory(Path, Folder) || Disk.IsSymlink(*Path) == ESymlinkResult::Symlink) { return false; }
		for (FString Dir = FPaths::GetPath(Path); FPaths::IsUnderDirectory(Dir, Folder) || Dir == Folder; Dir = FPaths::GetPath(Dir))
		{
			if (Disk.IsSymlink(*Dir) == ESymlinkResult::Symlink) { return false; }
			if (Dir == Folder || Dir.IsEmpty()) { break; }
		}
		return true;
	}

	static bool Install(const FString& Folder, const FString& Entry, TArray<FChange>& Changes, const FString& Fingerprint, FString& Error)
	{
		IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
		const bool bNewFolder = !Disk.DirectoryExists(*Folder);
		if (bNewFolder && !Disk.CreateDirectoryTree(*Folder)) { Error = TEXT("无法创建目录  ") + Folder; return false; }
		const FString Suffix = TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		auto Apply = [&]() -> bool
		{
			for (auto& Change : Changes)
			{
				const auto& Old = Change.Before;
				FChange::Encode(Change.Source, Old.Num() >= 3 && Old[0] == 0xef && Old[1] == 0xbb && Old[2] == 0xbf, Change.After);
				const FString Path = Folder / Change.File;
				const FString Temp = Path + Suffix;
				TUniquePtr<FArchive> Writer(IFileManager::Get().CreateFileWriter(*Temp, FILEWRITE_NoReplaceExisting));
				if (!Writer) { Error = TEXT("无法创建临时文件  ") + Temp; return false; }
				Change.Temp = Temp;
				Writer->Serialize(Change.After.GetData(), Change.After.Num());
				if (!Writer->Close() || Writer->IsError() || Writer->IsCriticalError())
				{
					Error = TEXT("无法写入临时文件  ") + Temp;
					return false;
				}
			}
			// Publish the set last. Verify the bytes actually moved aside, closing the preflight race.
			for (auto& Change : Changes)
			{
				const FString Path = Folder / Change.File;
				if (Change.bExisting)
				{
					const FString Backup = Change.Temp + TEXT(".bak");
					if (!Disk.MoveFile(*Backup, *Path)) { Error = TEXT("无法备份原文件  ") + Path; return false; }
					Change.Backup = Backup;
					if (!SameBytes(Backup, Change.Before)) { Error = TEXT("文件已被外部修改  ") + Path; return false; }
				}
				if (Disk.FileExists(*Path) || !Disk.MoveFile(*Path, *Change.Temp))
				{
					Error = TEXT("无法安装文件，请检查重名或权限  ") + Path;
					return false;
				}
				Change.bInstalled = true;
				Change.Temp.Reset();
			}
			FWorkspace Reload;
			if (!Reload.Open(Folder / Entry, Error) || !Reload.Valid() || Reload.Set().Fingerprint != Fingerprint)
			{
				Error = TEXT("写入后校验失败，请检查是否有其他程序在修改技能集。");
				return false;
			}
			// The compiler fingerprint excludes BOMs and drafts outside the current dependency closure.
			for (const auto& Change : Changes)
			{
				if (!SameBytes(Folder / Change.File, Change.After)) { Error = TEXT("写入后文件内容不符  ") + Change.File; return false; }
			}
			return true;
		};
		const bool bSuccess = Apply();
		for (int32 I = Changes.Num() - 1; I >= 0; --I)
		{
			const auto& Change = Changes[I];
			const FString Path = Folder / Change.File;
			if (!Change.Temp.IsEmpty() && !Disk.DeleteFile(*Change.Temp)) { Error += TEXT("\n临时文件保留于  ") + Change.Temp; }
			if (!bSuccess && Change.bInstalled && (!SameBytes(Path, Change.After) || !Disk.DeleteFile(*Path)))
			{
				Error += TEXT("\n请检查未回滚的文件  ") + Path;
			}
			if (!Change.Backup.IsEmpty())
			{
				const bool bDone = bSuccess ? Disk.DeleteFile(*Change.Backup) : !Disk.FileExists(*Path) && Disk.MoveFile(*Path, *Change.Backup);
				if (!bDone) { Error += TEXT("\n原件保留于  ") + Change.Backup; }
			}
		}
		if (!bSuccess && bNewFolder) { Disk.DeleteDirectory(*Folder); } // Empty only.
		return bSuccess;
	}

	struct FDestination
	{
		FString Folder, Set, Tree;
		bool bNewTree = true;

		FDestination(const FWorkspace& Workspace, bool bAppend, const FOptions& Options)
		{
			if (bAppend)
			{
				Folder = Workspace.Root();
				for (const FString& File : Workspace.Set().Dependencies)
				{
					if (File.EndsWith(TEXT(".dsks")) && FPaths::GetBaseFilename(File).Equals(Workspace.Set().SetId.ToString(), ESearchCase::IgnoreCase)) { Set = File; }
					if (File.EndsWith(TEXT(".dtr"))) { Tree = File; bNewTree = false; }
				}
			}
			else
			{
				Folder = Options.ParentFolder / Options.SetId;
				Set = Options.SetId + TEXT(".dsks");
			}
			if (bNewTree) { Tree = FPaths::GetBaseFilename(Set) + TEXT(".dtr"); }
		}
	};

	bool Create(const FWorkspace& Workspace, bool bAddToCurrent, const FOptions& Options,
		FString& OutSetPath, FName& OutState, FString& Error)
	{
		Error.Reset();
		auto Fail = [&](FString Reason) { Error = MoveTemp(Reason); return false; };
		if (Workspace.Dirty()) { return Fail(TEXT("请先保存所有改动，再创建技能。")); }
		if (bAddToCurrent && !Workspace.Valid()) { return Fail(TEXT("请先打开并校验当前技能集。")); }
		const FString& Id = Options.SkillId;
		if (!Identifier(Id) || (!bAddToCurrent && !Identifier(Options.SetId)))
		{
			return Fail(TEXT("标识须以字母、汉字或下划线开头，可含数字，最多 64 个字符，不能使用保留文件名。"));
		}
		for (TCHAR C : Options.DisplayName)
		{
			if (C < ' ' || C == '"' || C == '\\') { return Fail(TEXT("显示名称不能包含控制字符、双引号或反斜线。")); }
		}
		if (Options.DurationMs < 100 || Options.DurationMs > 60000 || Options.RadiusCm < 1 || Options.RadiusCm > 1000)
		{
			return Fail(TEXT("时长范围为 100–60000 ms，半径范围为 1–1000 cm。"));
		}
		const FDestination Target(Workspace, bAddToCurrent, Options);
		const FString& Folder = Target.Folder;
		const FString SetId = FPaths::GetBaseFilename(Target.Set);
		if (SetId.IsEmpty() || FPaths::IsRelative(Folder) || !FPaths::ValidatePath(Folder) || Folder.Contains(TEXT("/../"))
			|| Folder.Contains(TEXT("\\..\\")) || Folder.EndsWith(TEXT("/..")) || Folder.EndsWith(TEXT("\\..")))
		{
			return Fail(TEXT("请重新选择有效的绝对目录。"));
		}
		const Compiler::FCompiledSet Empty;
		const auto& Existing = bAddToCurrent ? Workspace.Set() : Empty;
		if (SetId.Equals(Id, ESearchCase::IgnoreCase) || Existing.Slots.Contains(FName(*Id)) ||
			Existing.Inputs.Contains(FName(*(TEXT("IA_") + Id))) || Existing.Inputs.FindKey(FName(*(TEXT("Input.") + Id))))
		{
			return Fail(TEXT("与技能集、槽位或输入重名，请换一个技能标识。"));
		}
		TArray<FChange> Changes;
		Changes.Emplace(Id + TEXT(".dsk"), SkillText(Options));
		Changes.Emplace(Target.Tree, Target.bNewTree
			? TEXT("StateTree(Name=\"Skills/ST_") + SetId + TEXT("\", Schema=SkillComponent)\n{\n    SkillRoutes {\n    }\n}\n")
			: Workspace.Draft(Target.Tree));
		Changes.Emplace(Target.Set, bAddToCurrent ? Workspace.Draft(Target.Set)
			: TEXT("SkillSet ") + SetId + TEXT("\n{\n    Backend = GAS\n    FrameRate = 60\n    InputBuffer = 150ms\n}\n"));
		IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
		for (auto& Change : Changes)
		{
			const FString Path = Folder / Change.File;
			if (!SafePath(Folder, Path)) { return Fail(TEXT("无法安全写入该路径  ") + Path); }
			if (bAddToCurrent && (Change.File == Target.Set || (!Target.bNewTree && Change.File == Target.Tree)))
			{
				Change.bExisting = true;
				if (Disk.IsReadOnly(*Path) || !FFileHelper::LoadFileToArray(Change.Before, *Path))
				{
					return Fail(TEXT("请确认文件可读写  ") + Path);
				}
			}
			else if (Disk.FileExists(*Path) || Disk.DirectoryExists(*Path)) { return Fail(TEXT("已有同名文件或目录  ") + Path); }
		}
		if (bAddToCurrent)
		{
			for (const auto& File : Workspace.Files())
			{
				if (!Workspace.MatchesDisk(File)) { return Fail(TEXT("文件已被外部修改，请重新打开技能集  ") + File); }
			}
		}
		if (!ExtendSet(Changes.Last().Source, Options, Existing, Target.bNewTree ? Target.Tree : FString()) ||
			!ExtendTree(Changes[1].Source, Id)) { return Fail(TEXT("无法定位技能集或路由的插入位置。")); }

		const FString SetPath = Folder / Target.Set;
		Compiler::FCompiledSet Result;
		TArray<Compiler::FIssue> Issues;
		if (!Compiler::CompileDraft(SetPath, [&](const FString& Path, FString& Out)
		{
			FString File = Path;
			if (!FPaths::MakePathRelativeTo(File, *(Folder + TEXT("/")))) { return false; }
			for (const auto& Change : Changes)
			{
				if (File == Change.File) { Out = Change.Source; return true; }
			}
			if (!Existing.Dependencies.Contains(File)) { return false; }
			Out = Workspace.Draft(File);
			return true;
		}, Result, Issues))
		{
			if (Options.bLayered && !Issues.IsEmpty() && Issues[0].Diagnostic.Code == TEXT("DSK3102"))
			{
				return Fail(TEXT("现有动画槽位或分组冲突，请关闭双臂分层或调整通道配置。"));
			}
			return Fail(Issues.IsEmpty() ? TEXT("预校验失败。") : TEXT("预校验失败  ") + Issues[0].Diagnostic.Code + TEXT("  ") + Issues[0].Diagnostic.Message);
		}
		// Runtime also checks exclusive layers, which the source compiler does not enforce.
		const auto* Skill = Result.Slots.Find(FName(*Id));
		const auto* Action = Skill ? Skill->FindAction(TEXT("Cast")) : nullptr;
		if (!Action) { return Fail(TEXT("无法解析生成的动作。")); }
		auto* Bindings = NewObject<UDreamSkillSet>();
		Bindings->Channels = Result.Channels;
		Bindings->ChannelSettings = Result.ChannelSettings;
		Bindings->AnimSet = Result.AnimSet;
		FDreamSkillAnimPlanData Plan;
		if (!FDreamSkillAnimPlan::Build(*Bindings, *Action, Plan, Error))
		{
			Error = (Options.bLayered ? TEXT("动画通道不兼容，请关闭双臂分层或调整通道配置。\n") : TEXT("请检查 Body 动画通道配置。\n")) + Error;
			return false;
		}
		if (!Install(Folder, Target.Set, Changes, Result.Fingerprint, Error)) { return false; }
		OutSetPath = SetPath;
		OutState = FName(*(Id + TEXT(".Cast")));
		return true;
	}

	static TSharedRef<SWidget> Field(const TCHAR* Caption, TSharedRef<SWidget> Control)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[SNew(SBox).WidthOverride(100)[Studio::Label(Caption, FStyleColors::Foreground)]]
			+ SHorizontalBox::Slot().FillWidth(1)[Control];
	}

	static TSharedRef<SWidget> TextField(FString& Value, const TCHAR* Hint)
	{
		return SNew(SEditableTextBox).Text(FText::FromString(Value)).HintText(FText::FromString(Hint))
			.OnTextChanged_Lambda([&Value](const FText& Text) { Value = Text.ToString().TrimStartAndEnd(); });
	}

	static FText Summary(const FWorkspace& Workspace, bool bAppend, const FOptions& Options)
	{
		const FDestination Target(Workspace, bAppend, Options);
		FString Files = Target.Folder + TEXT("\n新增    ") + Options.SkillId + TEXT(".dsk");
		if (Target.bNewTree) { Files += TEXT("    ") + Target.Tree; }
		Files += bAppend ? TEXT("\n修改    ") : TEXT("    ");
		Files += Target.Set;
		if (!Target.bNewTree) { Files += TEXT("    ") + Target.Tree; }
		return FText::FromString(Files);
	}
}

namespace UE::DreamSkill::Editor
{
	bool ShowSkillWizard(const FWorkspace& Workspace, bool bAddToCurrent, FString& OutSetPath, FName& OutState)
	{
		using namespace Wizard;
		if (Workspace.Dirty() || (bAddToCurrent && !Workspace.Valid()))
		{
			FMessageDialog::Open(EAppMsgType::Ok, INVTEXT("请先保存所有改动。添加技能还需要打开通过校验的技能集。"));
			return false;
		}
		FOptions Options;
		Options.ParentFolder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("DreamSource/Skill"));
		if (bAddToCurrent)
		{
			for (int32 I = 2; Workspace.Set().Slots.Contains(FName(*Options.SkillId)); ++I)
			{
				Options.SkillId = FString::Printf(TEXT("Strike%d"), I);
			}
		}
		const auto Dialog = SNew(SWindow).Title(bAddToCurrent ? INVTEXT("添加技能") : INVTEXT("新建技能集"))
			.SizingRule(ESizingRule::Autosized).SupportsMaximize(false).SupportsMinimize(false);
		auto Form = SNew(SVerticalBox);
		if (bAddToCurrent)
		{
			Form->AddSlot().AutoHeight().Padding(0, 5)[Field(TEXT("当前技能集"), Studio::Label(Workspace.Set().SetId.ToString(), FStyleColors::ForegroundHeader, 11, true))];
		}
		else
		{
			Form->AddSlot().AutoHeight().Padding(0, 5)
			[
				Field(TEXT("技能集标识"), SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1)[TextField(Options.SetId, TEXT("如 MyCombat"))]
				+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0)
				[
					Studio::Tool("Icons.FolderOpen", TEXT("选择父目录"), [&]
					{
						auto* Desktop = FDesktopPlatformModule::Get();
						FString Chosen;
						const void* Parent = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(Dialog);
						if (Desktop && Desktop->OpenDirectoryDialog(Parent, TEXT("选择技能集的父目录"), Options.ParentFolder, Chosen))
						{
							Options.ParentFolder = FPaths::ConvertRelativePathToFull(Chosen);
						}
					}, TEXT("自动创建与技能集同名的子目录"))
				])
			];
		}
		Form->AddSlot().AutoHeight().Padding(0, 5)[Field(TEXT("技能标识"), TextField(Options.SkillId, TEXT("同时用作槽位和文件名")))];
		Form->AddSlot().AutoHeight().Padding(0, 5)[Field(TEXT("显示名称"), TextField(Options.DisplayName, TEXT("可选，默认使用技能标识")))];
		Form->AddSlot().AutoHeight().Padding(0, 5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[Field(TEXT("动作时长  ms"), SNew(SSpinBox<int32>).Value(Options.DurationMs)
				.MinValue(100).MaxValue(60000).MaxSliderValue(3000).OnValueChanged_Lambda([&](int32 Value) { Options.DurationMs = Value; }))]
			+ SHorizontalBox::Slot().FillWidth(1).Padding(24, 0)[Field(TEXT("命中半径  cm"), SNew(SSpinBox<int32>).Value(Options.RadiusCm)
				.MinValue(1).MaxValue(1000).MaxSliderValue(150).OnValueChanged_Lambda([&](int32 Value) { Options.RadiusCm = Value; }))]
		];
		Form->AddSlot().AutoHeight().Padding(0, 5)
		[
			Field(TEXT("动画通道"), SNew(SCheckBox).IsChecked(ECheckBoxState::Checked)
				.OnCheckStateChanged_Lambda([&](ECheckBoxState State) { Options.bLayered = State == ECheckBoxState::Checked; })
				[Studio::Label(TEXT("在 Body 主层上添加 RightArm 和 LeftArm 分层"))])
		];
		Form->AddSlot().AutoHeight().Padding(0, 10, 0, 4)
		[
			Studio::Surface(FStyleColors::Recessed, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[SNew(STextBlock).Font(Studio::Font(10, true)).ColorAndOpacity(FStyleColors::AccentBlue).WrapTextAt(490)
				.Text_Lambda([&] { return FText::FromString(TEXT("IA_") + Options.SkillId + TEXT("    →    ") + Options.SkillId + TEXT(".Cast    →    Idle")); })]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)
			[SNew(STextBlock).Font(Studio::Font(9)).WrapTextAt(490).Text_Lambda([&] { return Summary(Workspace, bAddToCurrent, Options); })]
			+ SVerticalBox::Slot().AutoHeight()
			[Studio::Label(TEXT("可直接回放输入。动画、伤害和输入资产需在项目中绑定。"), FStyleColors::Foreground, 9)], 12, true)
		];
		bool bCreated = false;
		FString Error;
		Form->AddSlot().AutoHeight().Padding(0, 4)
			[SNew(STextBlock).ColorAndOpacity(FStyleColors::Error).WrapTextAt(510).Text_Lambda([&] { return FText::FromString(Error); })];
		Form->AddSlot().AutoHeight().HAlign(HAlign_Right)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)
			[Studio::Tool(NAME_None, TEXT("取消"), [&] { Dialog->RequestDestroyWindow(); })]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				Studio::Surface(FStyleColors::Primary, Studio::Tool("Icons.Plus", bAddToCurrent ? TEXT("确认添加并保存") : TEXT("创建并打开"), [&]
				{
					bCreated = Create(Workspace, bAddToCurrent, Options, OutSetPath, OutState, Error);
					if (!bCreated) { return; }
					if (!Error.IsEmpty()) { FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error)); }
					Dialog->RequestDestroyWindow();
				}, TEXT("先校验整套源码，再写入上方列出的文件"), FStyleColors::ForegroundHover), FMargin(4, 1), true)
			]
		];
		Dialog->SetContent(SNew(SBox).WidthOverride(560)[Studio::Surface(FStyleColors::Panel, Form, 20)]);
		FSlateApplication::Get().AddModalWindow(Dialog, FSlateApplication::Get().GetActiveTopLevelWindow());
		return bCreated;
	}

	bool FWorkspace::SaveAll(FString& Error)
	{
		Error.Reset();
		if (!Dirty()) { return true; }
		if (!Valid()) { Error = TEXT("技能集尚未通过校验，所有草稿均已保留。"); return false; }

		IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
		TArray<Wizard::FChange> Changes;
		TArray<FString> Names = Files();
		Names.Remove(Entry);
		Names.Add(Entry); // When the set also changed, publish it after its dependencies.
		for (const auto& File : Names)
		{
			const bool bWrite = Dirty(File);
			if (!bWrite && !Result.Dependencies.Contains(File)) { continue; }
			const FString Path = Folder / File;
			if (!Wizard::SafePath(Folder, Path) || (bWrite && Disk.IsReadOnly(*Path)))
			{
				Error = TEXT("文件只读或路径不安全，未保存任何草稿  ") + File;
				return false;
			}
			if (!MatchesDisk(File))
			{
				Error = TEXT("文件已被外部修改或无法读取，未保存任何草稿  ") + File;
				return false;
			}
			if (!bWrite) { continue; }
			const FBuffer& Buffer = Buffers.FindChecked(File);
			auto& Change = Changes.Emplace_GetRef(File, Buffer.Draft);
			Change.bExisting = true;
			// Use the original snapshot for the second check when the file is moved aside.
			Wizard::FChange::Encode(Buffer.Saved, Buffer.bBom, Change.Before);
		}
		if (!Wizard::Install(Folder, Entry, Changes, Result.Fingerprint, Error)) { return false; }
		for (auto& Change : Changes) { Buffers.FindChecked(Change.File).Saved = MoveTemp(Change.Source); }
		LastTyped = 0;
		return true;
	}
}
