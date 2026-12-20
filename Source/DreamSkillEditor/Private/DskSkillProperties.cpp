// Copyright DreamMoon. All Rights Reserved.

#include "DskSkillProperties.h"
#include "DreamSkillTrack.h"
#include "DskWorkspace.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Editor
{
	namespace Properties
	{
		using namespace Lang;

		static int32 Child(const FDocument& Doc, int32 Parent, ENodeKind Kind, const FString& Name)
		{
			for (int32 Index : Doc.Nodes[Parent].Children)
			{
				const auto& Node = Doc.Nodes[Index];
				if (Node.Kind == Kind && Node.Name == Name) { return Index; }
			}
			return INDEX_NONE;
		}

		static FString Quoted(FString Value)
		{
			Value.ReplaceInline(TEXT("\\"), TEXT("\\\\"));
			Value.ReplaceInline(TEXT("\""), TEXT("\\\""));
			Value.ReplaceInline(TEXT("\r"), TEXT("\\r"));
			Value.ReplaceInline(TEXT("\n"), TEXT("\\n"));
			Value.ReplaceInline(TEXT("\t"), TEXT("\\t"));
			return TEXT("\"") + Value + TEXT("\"");
		}

		// The compiler checks semantics. First fence each edit to a single statement,
		// even if a second declaration would otherwise compile successfully.
		static bool SingleValue(const FString& Text, bool Declaration, bool Parameter)
		{
			TArray<FToken> Tokens;
			TArray<FDiagnostic> Issues;
			if (Text.IsEmpty() || !Tokenize(Text, Tokens, Issues)) { return false; }
			int32 Part = 0;
			const int32 Assignment = Parameter ? 2 : 1;
			for (const auto& Token : Tokens)
			{
				if (Token.Is(ETokenKind::Whitespace) || Token.Is(ETokenKind::EndOfFile)) { continue; }
				if (Token.IsTrivia() || Token.Is(ETokenKind::Newline) ||
					(Token.Is(ETokenKind::Symbol) && (Token.Text == TEXT("{") || Token.Text == TEXT("}")))) { return false; }
				if (Declaration && Part < Assignment && !Token.Is(ETokenKind::Identifier)) { return false; }
				if (Declaration && Part == Assignment && (!Token.Is(ETokenKind::Symbol) || Token.Text != TEXT("="))) { return false; }
				++Part;
			}
			return Declaration ? Part > Assignment + 1 : Part > 0;
		}

		struct FPatch
		{
			int32 Offset, Length;
			FString Replacement;
		};

		static FString Indent(const FString& Text, int32 Offset)
		{
			int32 Start = Offset;
			while (Start > 0 && (Text[Start - 1] == ' ' || Text[Start - 1] == '\t')) { --Start; }
			if (Start && Text[Start - 1] != '\n' && Text[Start - 1] != '\r') { return {}; }
			return Text.Mid(Start, Offset - Start);
		}

		static FPatch Insert(const FDocument& Doc, const FSkillPropertyGroup& Section, const TArray<FString>& Lines)
		{
			const auto& Owner = Doc.Nodes[Section.Owner];
			const auto& Text = Doc.Source;
			const FString Eol = Text.Contains(TEXT("\r\n")) ? TEXT("\r\n") : Text.Contains(TEXT("\r")) ? TEXT("\r") : TEXT("\n");
			const FString Base = Indent(Text, Owner.Span.Offset);
			const FString Unit = Base.Contains(TEXT("\t")) ? TEXT("\t") : TEXT("    ");
			FString Inner = Owner.Children.IsEmpty() ? FString() : Indent(Text, Doc.Nodes[Owner.Children[0]].Span.Offset);
			if (Inner.IsEmpty()) { Inner = Base + Unit; }
			const int32 Close = Owner.Span.End() - 1;
			const int32 Start = Close - Indent(Text, Close).Len();
			const bool bOwnLine = Start > 0 && (Text[Start - 1] == '\n' || Text[Start - 1] == '\r');
			FString Result = bOwnLine ? FString() : Eol;
			const bool bWrap = !Section.MissingGroup.IsEmpty();
			if (bWrap) { Result += Inner + Section.MissingGroup + TEXT(" {") + Eol; }
			for (const auto& Line : Lines) { Result += Inner + (bWrap ? Unit : FString()) + Line + Eol; }
			if (bWrap) { Result += Inner + TEXT("}") + Eol; }
			if (!bOwnLine) { Result += Base; }
			return { Start, 0, MoveTemp(Result) };
		}
	}

	const Lang::FSpan* FSkillProperties::EffectSite(FName Id) const
	{
		FString Slot, ActionName;
		if (!State.ToString().Split(TEXT("."), &Slot, &ActionName)) { return nullptr; }
		const int32 Action = Properties::Child(Source, Source.Root, Lang::ENodeKind::Action, ActionName);
		if (Action == INDEX_NONE) { return nullptr; }
		const int32 Group = Properties::Child(Source, Action, Lang::ENodeKind::Group, TEXT("Effects"));
		if (Group == INDEX_NONE) { return nullptr; }
		for (int32 Index : Source.Nodes[Group].Children)
		{
			const auto& Node = Source.Nodes[Index];
			if (FName(*Node.Name) == Id) { return &Node.Span; }
		}
		return nullptr;
	}

	bool FSkillProperties::Open(const FWorkspace& Workspace, FName Selected, FString& Error)
	{
		using namespace Lang;
		*this = FSkillProperties();
		Error = TEXT("请校验技能集并选择一个动作。");
		FString Slot, ActionName;
		if (!Workspace.Valid() || !Selected.ToString().Split(TEXT("."), &Slot, &ActionName) || !Workspace.FindAction(Selected)) { return false; }
		const auto* Skill = Workspace.Set().Slots.Find(FName(*Slot));
		if (!Skill) { return false; }
		const auto* Path = Workspace.Set().Dependencies.FindByPredicate([&](const FString& Item)
		{
			return Item.EndsWith(TEXT(".dsk")) && FPaths::GetBaseFilename(Item).Equals(Skill->SkillId.ToString(), ESearchCase::IgnoreCase);
		});
		TArray<FDiagnostic> Diagnostics;
		if (!Path || !Parse(Workspace.Draft(*Path), Source, Diagnostics, *Path)
			|| Source.Nodes[Source.Root].Kind != ENodeKind::Skill || FName(*Source.Nodes[Source.Root].Name) != Skill->SkillId)
		{
			Error = TEXT("无法定位技能声明，请在源码页检查技能文件。");
			return false;
		}
		Folder = Workspace.Root();
		Fingerprint = Workspace.Set().Fingerprint;
		State = Selected;
		const int32 Root = Source.Root;
		const auto& SkillNode = Source.Nodes[Root];
		const bool bInherited = !SkillNode.Base.IsEmpty();
		auto Note = [&](int32 Owner, FString Title, FString Reason)
		{
			auto& Section = Sections.AddDefaulted_GetRef();
			Section.Title = MoveTemp(Title);
			Section.Owner = Owner;
			Section.ReadOnly = MoveTemp(Reason);
		};
		bool bShared = false;
		for (const auto& Pair : Workspace.Set().Slots)
		{
			if (Pair.Key != FName(*Slot) && Pair.Value.SkillId == Skill->SkillId) { bShared = true; break; }
		}
		for (const FString& FileName : Workspace.Set().Dependencies)
		{
			if (bShared || FileName == File() || !FileName.EndsWith(TEXT(".dsk"))) { continue; }
			const FString Other = Workspace.Draft(FileName);
			FDocument Parsed;
			if (Other.Contains(TEXT(":")) && Parse(Other, Parsed, Diagnostics, FileName)
				&& Parsed.Nodes[Parsed.Root].Base == SkillNode.Name) { bShared = true; }
		}
		if (bShared || IFileManager::Get().IsReadOnly(*(Folder / File())))
		{
			Note(Root, TEXT("技能 · ") + SkillNode.Name, bShared ? TEXT("其他槽位或技能也使用此定义，请在源码中检查共享范围。") : TEXT("此技能文件只读。"));
			Error.Reset();
			return true;
		}
		auto Add = [&](int32 Owner, FString Title, const FString& Group, std::initializer_list<const TCHAR*> Keys,
			const TCHAR* Extra = nullptr, bool Expanded = false)
		{
			const int32 Block = Group.IsEmpty() ? Owner : Properties::Child(Source, Owner, ENodeKind::Group, Group);
			if (bInherited && Block == INDEX_NONE) { return; }
			auto& Section = Sections.AddDefaulted_GetRef();
			Section.Title = MoveTemp(Title);
			Section.Owner = Block == INDEX_NONE ? Owner : Block;
			if (Block == INDEX_NONE) { Section.MissingGroup = Group; }
			Section.bExpanded = Expanded;
			auto Append = [&](FString Key, int32 Index)
			{
				if (bInherited && Index == INDEX_NONE) { return; }
				Section.Fields.Add(Fields.Num());
				auto& Prop = Fields.AddDefaulted_GetRef();
				Prop.Key = MoveTemp(Key);
				Prop.bBuiltIn = Keys.size() > 0;
				Prop.Node = Index;
				Prop.bText = (Owner == Root && Group.IsEmpty() && Prop.Key == TEXT("Name"))
					|| (Source.Nodes[Owner].Kind == ENodeKind::Action && Group.IsEmpty() && Prop.Key == TEXT("Stage"));
				if (Index == INDEX_NONE) { return; }
				const auto& Node = Source.Nodes[Index];
				Prop.Value = Source.Slice(Node.ValueSpan);
				// Never silently expose an inherited declaration by removing a local override.
				Prop.bCanRemove = !bInherited && (Node.Kind == ENodeKind::Field || Node.Kind == ENodeKind::Parameter)
					&& (Block != Owner || Owner == Root || Source.Nodes[Owner].Kind == ENodeKind::Action)
					&& !(Owner == Root && Group.IsEmpty() && (Prop.Key == TEXT("Entry") || Prop.Key == TEXT("Ability")))
					&& !(Group.IsEmpty() && (Prop.Key == TEXT("Duration") || Prop.Key == TEXT("Instant")));
				if (Node.Kind == ENodeKind::Parameter) { Prop.Hint = Node.Type; }
				if (Group == TEXT("View") && (Prop.Key == TEXT("Mode") || Prop.Key == TEXT("Enter")
					|| Prop.Key == TEXT("Return") || Prop.Key == TEXT("Recover"))) { Prop.bCanRemove = false; }
				if (Prop.bText)
				{
					const auto* Token = Source.Tokens.FindByPredicate([&](const auto& T) { return T.Span.Offset == Node.ValueSpan.Offset; });
					if (Token && Token->Is(ETokenKind::String)) { Prop.Value = Token->Text; }
					else { Prop.bText = false; } // Preserve a constant reference as an expression.
				}
			};
			for (const TCHAR* Key : Keys)
			{
				Append(Key, Block == INDEX_NONE ? INDEX_NONE : Properties::Child(Source, Block, ENodeKind::Field, Key));
			}
			if (Keys.size() == 0 && Block != INDEX_NONE)
			{
				for (int32 Child : Source.Nodes[Block].Children)
				{
					const auto& Node = Source.Nodes[Child];
					if (Node.Kind == ENodeKind::Field || Node.Kind == ENodeKind::Parameter
						|| Node.Kind == ENodeKind::Call || Node.Kind == ENodeKind::Transition) { Append(Node.Name, Child); }
				}
			}
			if (Extra && !bInherited)
			{
				Section.Fields.Add(Fields.Num());
				auto& Prop = Fields.AddDefaulted_GetRef();
				Prop.bDeclaration = true;
				Prop.Key = TEXT("+");
				Prop.Hint = Extra;
			}
			if (Section.Fields.IsEmpty()) { Sections.Pop(); }
		};
		if (bInherited) { Note(Root, TEXT("继承自 ") + SkillNode.Base, TEXT("仅编辑本文件中已有的字段，继承项请在基类源码中修改。")); }
		Add(Root, TEXT("技能 · ") + SkillNode.Name, {}, { TEXT("Name"), TEXT("Type"), TEXT("Ability"), TEXT("Entry"), TEXT("Tags"), TEXT("Cooldown") }, nullptr, true);
		Add(Root, TEXT("技能消耗"), TEXT("Cost"), {}, TEXT("Mana = 10"));
		Add(Root, TEXT("施放条件"), TEXT("Require"), { TEXT("Blocked"), TEXT("Target"), TEXT("MaxDistance"), TEXT("When") });
		Add(Root, TEXT("参数"), TEXT("Params"), {}, TEXT("Float Scale = 1.2"));
		Add(Root, TEXT("触发条件"), TEXT("Trigger"), { TEXT("On"), TEXT("Chance"), TEXT("When"), TEXT("Dedup") });
		const int32 Action = Properties::Child(Source, Root, ENodeKind::Action, ActionName);
		if (Action == INDEX_NONE || Source.Nodes[Action].ValueSpan.Length)
		{
			Note(Action == INDEX_NONE ? Root : Action, TEXT("动作 · ") + ActionName, TEXT("继承或模板动作只读，请查看源码。"));
		}
		else
		{
			Add(Action, TEXT("动作 · ") + ActionName, {}, { TEXT("Duration"), TEXT("Instant"), TEXT("FrameRate"), TEXT("Stage"), TEXT("StageClock") }, nullptr, true);
			if (Properties::Child(Source, Action, ENodeKind::Group, TEXT("View")) != INDEX_NONE)
			{
				Add(Action, TEXT("观看者演出 · View"), TEXT("View"), { TEXT("Mode"), TEXT("Enter"), TEXT("Return"), TEXT("Recover"),
					TEXT("Exposure"), TEXT("Fade"), TEXT("HideHUD"), TEXT("BlockMove"), TEXT("BlockLook") }, nullptr, true);
			}
			const int32 Effects = Properties::Child(Source, Action, ENodeKind::Group, TEXT("Effects"));
			if (Effects != INDEX_NONE)
			{
				for (int32 Event : Source.Nodes[Effects].Children)
				{
					const auto& Node = Source.Nodes[Event];
					if (Node.Kind != ENodeKind::Group) { continue; }
					Add(Event, TEXT("演出 · ") + Node.Name, {}, { TEXT("Start"), TEXT("End"), TEXT("FadeIn"),
						TEXT("FadeOut"), TEXT("Strength"), TEXT("Layer"), TEXT("Budget") });
					if (Sections.Num() && Sections.Last().Owner == Event) { Sections.Last().EffectId = FName(*Node.Name); }
				}
			}
			Add(Action, TEXT("动作消耗"), TEXT("Cost"), {}, TEXT("Stamina = 5"));
			Add(Action, TEXT("动作标记"), TEXT("Markers"), {}, TEXT("Impact = 150ms"));
			Add(Action, TEXT("动作角色"), TEXT("Roles"), {}, TEXT("Target = Self"));
			Add(Action, TEXT("属性快照"), TEXT("Snapshot"), {}, TEXT("Attack = Caster.Attack"));
			Add(Action, TEXT("动作跳转"), TEXT("Transitions"), {});
			Add(Action, TEXT("即时执行"), TEXT("Execute"), {});
			for (int32 Child : Source.Nodes[Action].Children)
			{
				const auto& Node = Source.Nodes[Child];
				if (Node.Kind == ENodeKind::Handler) { Add(Child, TEXT("事件 · ") + Source.Slice(Node.HeaderSpan), {}, {}); }
			}
		}
		for (int32 Child : SkillNode.Children)
		{
			const auto& Node = Source.Nodes[Child];
			if (Node.Kind != ENodeKind::Hit && Node.Kind != ENodeKind::Projectile) { continue; }
			const bool bHit = Node.Kind == ENodeKind::Hit;
			const FString Title = (bHit ? TEXT("命中 · ") : TEXT("投射物 · ")) + Node.Name;
			if (Node.ValueSpan.Length) { Note(Child, Title, TEXT("共享模板只读 · ") + Source.Slice(Node.ValueSpan)); }
			else if (bHit)
			{
				Add(Child, Title, {}, { TEXT("Shape"), TEXT("Origin"), TEXT("Socket"), TEXT("From"), TEXT("To"), TEXT("Radius"),
					TEXT("HalfHeight"), TEXT("HalfExtent"), TEXT("Samples"), TEXT("Filter"), TEXT("Policy"), TEXT("Effect"), TEXT("Power") });
			}
			else { Add(Child, Title, {}, { TEXT("Actor"), TEXT("Speed"), TEXT("Lifetime"), TEXT("Filter"), TEXT("Policy"), TEXT("Effect"), TEXT("Power") }); }
		}
		Error.Reset();
		return true;
	}

	bool FSkillProperties::OpenTrack(const FWorkspace& Workspace, FName Selected, FName Id,
		const FDreamSkillTrackSchema& Schema, int32 AtMs, FString& Error)
	{
		using namespace Lang;
		if (!Open(Workspace, Selected, Error)) { return false; }
		const auto* Action = Workspace.FindAction(Selected);
		const int32 Local = Properties::Child(Source, Source.Root, ENodeKind::Action, Action->Id.ToString());
		if (!Sections.IsEmpty() && Sections[0].Owner == Source.Root && !Sections[0].ReadOnly.IsEmpty())
		{
			Error = Sections[0].ReadOnly;
			return false;
		}
		if (Local == INDEX_NONE || Source.Nodes[Local].ValueSpan.Length || Action->DurationMs <= 0)
		{
			Error = TEXT("请选择有时长的本地动作。继承、模板和即时动作无法添加轨道。");
			return false;
		}
		const int32 Block = Properties::Child(Source, Local, ENodeKind::Group, TEXT("Tracks"));
		const int32 Event = Id.IsNone() || Block == INDEX_NONE ? INDEX_NONE :
			Properties::Child(Source, Block, ENodeKind::Group, Id.ToString());
		if (!Id.IsNone() && Event == INDEX_NONE)
		{
			Error = TEXT("此轨道没有本地声明，请检查模板或继承。");
			return false;
		}
		Sections.Reset();
		Fields.Reset();
		auto& Section = Sections.AddDefaulted_GetRef();
		Section.Title = Schema.Type.ToString();
		Section.Owner = Event != INDEX_NONE ? Event : Block != INDEX_NONE ? Block : Local;
		if (Block == INDEX_NONE) { Section.MissingGroup = TEXT("Tracks"); }
		auto Append = [&](FString Key, FString Initial, bool bOptional)
		{
			Section.Fields.Add(Fields.Num());
			auto& Field = Fields.AddDefaulted_GetRef();
			Field.Key = MoveTemp(Key);
			if (Id.IsNone()) { Field.Value = MoveTemp(Initial); return; }
			Field.Node = Properties::Child(Source, Event, ENodeKind::Field, Field.Key);
			if (Field.Node != INDEX_NONE)
			{
				Field.Value = Source.Slice(Source.Nodes[Field.Node].ValueSpan);
				Field.bCanRemove = bOptional;
			}
		};
		const int32 Start = FMath::Clamp(AtMs, 0, Action->DurationMs - 1);
		Append(TEXT("Start"), FString::FromInt(Start) + TEXT("ms"), false);
		Append(TEXT("End"), FString::FromInt(Start + FMath::Min(250, Action->DurationMs - Start)) + TEXT("ms"), false);
		for (const auto& Param : Schema.Fields)
		{
			Append(Param.Name.ToString(), Param.DefaultValue, !Param.bRequired);
		}
		return true;
	}

	bool FSkillProperties::CreateTrack(FWorkspace& Workspace, const FString& Id, const FDreamSkillTrackSchema& Schema,
		const TMap<int32, FString>& Edits, FString& Error) const
	{
		if (!CheckRevision(Workspace, Error) || Sections.Num() != 1) { return false; }
		TArray<Lang::FToken> Tokens;
		TArray<Lang::FDiagnostic> Issues;
		if (Id.Len() >= NAME_SIZE || !Lang::Tokenize(Id, Tokens, Issues) || Tokens.Num() != 2 ||
			!Tokens[0].Is(Lang::ETokenKind::Identifier) || FName(*Id).IsNone())
		{
			Error = TEXT("请输入单个有效的轨道名称。");
			return false;
		}
		const auto& Section = Sections[0];
		const FString Pad = Properties::Indent(Source.Source, Source.Nodes[Section.Owner].Span.Offset).Contains(TEXT("\t")) ? TEXT("\t") : TEXT("    ");
		TArray<FString> Lines{Id + TEXT(" {"), Pad + TEXT("Type = ") + Schema.Type.ToString(),
			Pad + TEXT("Version = ") + FString::FromInt(Schema.Version)};
		for (int32 Index : Section.Fields)
		{
			const auto& Field = Fields[Index];
			const auto* Edit = Edits.Find(Index);
			const FString Value = Edit ? Edit->TrimStartAndEnd() : Field.Value;
			if (Value.IsEmpty() && Index >= 2 && !Schema.Fields[Index - 2].bRequired) { continue; }
			if (!Properties::SingleValue(Value, false, false))
			{
				Error = Field.Key + TEXT(" 需要有效的单行值。");
				return false;
			}
			Lines.Add(Pad + Field.Key + TEXT(" = ") + Value);
		}
		Lines.Add(TEXT("}"));
		const auto Patch = Properties::Insert(Source, Section, Lines);
		FString Draft = Source.Source;
		Draft.InsertAt(Patch.Offset, Patch.Replacement);
		return Workspace.ApplyDraft(File(), MoveTemp(Draft), Error);
	}

	bool FSkillProperties::CheckRevision(const FWorkspace& Workspace, FString& Error) const
	{
		Error.Reset();
		if (!Workspace.Valid() || !Workspace.FindAction(State) || Workspace.Root() != Folder
			|| Workspace.Set().Fingerprint != Fingerprint || !Workspace.Draft(File()).Equals(Source.Source, ESearchCase::CaseSensitive))
		{
			Error = TEXT("技能源码已变化，请重新打开属性后编辑。");
			return false;
		}
		if (IFileManager::Get().IsReadOnly(*(Folder / File())) || !Workspace.MatchesDisk(File()))
		{
			Error = TEXT("技能文件只读或已被外部修改，请先核对磁盘文件。");
			return false;
		}
		return true;
	}

	bool FSkillProperties::Apply(FWorkspace& Workspace, const TMap<int32, FString>& Edits, FString& Error, const TSet<int32>& Removed) const
	{
		if (!CheckRevision(Workspace, Error)) { return false; }
		for (const auto& Pair : Edits)
		{
			if (!Fields.IsValidIndex(Pair.Key)) { Error = TEXT("属性已失效，请重新打开面板。"); return false; }
		}
		for (const int32 Index : Removed)
		{
			if (!Fields.IsValidIndex(Index) || !Fields[Index].bCanRemove) { Error = TEXT("无法移除此声明。"); return false; }
		}
		TArray<Properties::FPatch> Patches;
		for (const auto& Section : Sections)
		{
			TArray<FString> Lines;
			for (int32 Index : Section.Fields)
			{
				const FString* Edit = Edits.Find(Index);
				const auto& Prop = Fields[Index];
				if (Removed.Contains(Index))
				{
					const auto& Statement = Source.Nodes[Prop.Node].Span;
					// Delete just the declaration. Nearby comments, braces and line endings are owned by the author.
					Patches.Add({ Statement.Offset, Statement.Length, FString() });
					continue;
				}
				if (!Edit || Edit->Equals(Prop.Value, ESearchCase::CaseSensitive)) { continue; }
				const FString Value = Prop.bText ? Properties::Quoted(*Edit) : Edit->TrimStartAndEnd();
				const bool bParams = Section.MissingGroup == TEXT("Params") || Source.Nodes[Section.Owner].Keyword == TEXT("Params");
				if (!Properties::SingleValue(Value, Prop.bDeclaration, bParams))
				{
					Error = Section.Title + TEXT(" · ") + Prop.Key + TEXT(" 需要单行有效表达式，不能插入注释或其他声明。");
					return false;
				}
				if (Prop.Node == INDEX_NONE) { Lines.Add(Prop.bDeclaration ? Value : Prop.Key + TEXT(" = ") + Value); }
				else
				{
					const auto& Span = Source.Nodes[Prop.Node].ValueSpan;
					Patches.Add({Span.Offset, Span.Length, Value});
				}
			}
			if (Lines.Num()) { Patches.Add(Properties::Insert(Source, Section, Lines)); }
		}
		if (Patches.IsEmpty()) { Error = TEXT("没有待应用的改动。"); return false; }
		Patches.StableSort([](const auto& A, const auto& B) { return A.Offset > B.Offset; });
		FString Draft = Source.Source;
		for (const auto& Patch : Patches)
		{
			Draft.RemoveAt(Patch.Offset, Patch.Length, EAllowShrinking::No);
			Draft.InsertAt(Patch.Offset, Patch.Replacement);
		}
		return Workspace.ApplyDraft(File(), MoveTemp(Draft), Error);
	}
}
