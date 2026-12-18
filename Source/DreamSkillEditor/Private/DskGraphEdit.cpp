// Copyright DreamMoon. All Rights Reserved.

#include "DskGraphEdit.h"
#include "Algo/Find.h"
#include "DskWorkspace.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Editor::GraphEdit
{
	static bool Fail(FString& Error, const TCHAR* Message)
	{
		Error = Message;
		return false;
	}

	static bool Identifier(const FString& Text)
	{
		TArray<Lang::FToken> Tokens;
		TArray<Lang::FDiagnostic> Diagnostics;
		return !Text.IsEmpty() && Text.Len() < NAME_SIZE && !Text.Equals(TEXT("None"), ESearchCase::IgnoreCase) &&
			Lang::Tokenize(Text, Tokens, Diagnostics) && Tokens.Num() == 2 && Tokens[0].Is(Lang::ETokenKind::Identifier);
	}

	static bool Reference(FName Name)
	{
		TArray<FString> Parts;
		Name.ToString().ParseIntoArray(Parts, TEXT("."), false);
		for (const auto& Part : Parts) { if (!Identifier(Part)) { return false; } }
		return !Parts.IsEmpty();
	}

	static FString Newline(const FString& Source)
	{
		return Source.Contains(TEXT("\r\n")) ? TEXT("\r\n") : Source.Contains(TEXT("\r")) ? TEXT("\r") : TEXT("\n");
	}

	static void Insert(FString& Source, int32 Close, const FString& Lines, const FString& Indent)
	{
		int32 Start = Close;
		while (Start > 0 && (Source[Start - 1] == ' ' || Source[Start - 1] == '\t')) { --Start; }
		const bool bInline = Start > 0 && Source[Start - 1] != '\r' && Source[Start - 1] != '\n';
		const FString NL = Newline(Source);
		Source.InsertAt(bInline ? Close : Start, (bInline ? NL : FString()) + Lines + NL + (bInline ? Indent : FString()));
	}

	static FString LocalFile(const FWorkspace& Workspace, FName Slot)
	{
		const auto& Set = Workspace.Set();
		const auto* Skill = Set.Slots.Find(Slot);
		if (!Skill) { return {}; }
		for (const auto& Pair : Set.Slots)
		{
			if (Pair.Key != Slot && Pair.Value.SkillId == Skill->SkillId) { return {}; }
		}
		for (const FString& File : Set.Dependencies)
		{
			if (File.EndsWith(TEXT(".dsk")) && FPaths::GetBaseFilename(File).Equals(Skill->SkillId.ToString(), ESearchCase::IgnoreCase)) { return File; }
		}
		return {};
	}

	bool AddAction(FWorkspace& Workspace, FName Slot, const FString& Id, int32 DurationMs, FString& Error)
	{
		Error.Reset();
		const FString File = LocalFile(Workspace, Slot);
		if (File.IsEmpty()) { return Fail(Error, TEXT("请选择独立技能槽位。共享技能请在源码中编辑。")); }
		if (!Identifier(Id) || Id.Equals(TEXT("End"), ESearchCase::IgnoreCase) || Slot.ToString().Len() + 1 + Id.Len() >= NAME_SIZE
			|| Workspace.Set().Slots.FindChecked(Slot).FindAction(FName(*Id)) || DurationMs <= 0)
		{
			return Fail(Error, TEXT("动作需要唯一的合法标识和正整数毫秒时长，End 为保留名称。"));
		}
		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Diagnostics;
		if (!Lang::Parse(Workspace.Draft(File), Doc, Diagnostics, File)) { return Fail(Error, TEXT("无法定位技能定义。")); }
		FString Source = MoveTemp(Doc.Source);
		const FString NL = Newline(Source);
		const FString Lines = TEXT("    Action ") + Id + TEXT(" {") + NL + TEXT("        Duration = ") + FString::FromInt(DurationMs)
			+ TEXT("ms") + NL + TEXT("        Transitions { Finish -> End on Completed }") + NL + TEXT("    }");
		Insert(Source, Doc.Nodes[Doc.Root].Span.End() - 1, Lines, {});
		const FName State(*(Slot.ToString() + TEXT(".") + Id));
		return Workspace.ApplyDraft(File, MoveTemp(Source), Error, [&](const FWorkspace& Candidate)
		{
			const auto* Action = Candidate.FindAction(State);
			return (Action && Action->DurationMs == DurationMs) || Fail(Error, TEXT("校验后未找到新动作。"));
		});
	}

	struct FSite
	{
		FString File, Source;
		Lang::FSpan Span;
		bool bOverride = false;
		bool bExplicitPriority = false;
	};

	static const FDreamSkillRoute* Find(const FWorkspace& Workspace, FName From, FName Id)
	{
		return Workspace.Set().Routes.FindByPredicate([=](const FDreamSkillRoute& Item) { return Item.From == From && Item.Edge.Id == Id; });
	}

	// The compiler expands wildcard routes and templates. Only edit one unambiguous authored statement.
	static bool Locate(const FWorkspace& Workspace, FGuid Route, FSite& Site, FEdge& Out, FString& Error)
	{
		const auto* Item = Workspace.Set().Routes.FindByPredicate([Route](const FDreamSkillRoute& R) { return R.StableId == Route; });
		if (!Route.IsValid() || !Item) { return Fail(Error, TEXT("转移已失效，请重新选择。")); }
		const auto& Edge = Item->Edge;
		Site.File = Edge.SourceFile;
		Site.Source = Workspace.Draft(Site.File);
		Site.bOverride = Item->bOverride;
		Out = { Item->From, Edge.Id, Edge.Target, Edge.Trigger, Edge.Window, NAME_None, Edge.Fallback, Edge.Guard };
		TArray<Lang::FDiagnostic> Diagnostics;
		if (Site.File.EndsWith(TEXT(".dtr")))
		{
			Lang::FRouteDocument Tree;
			if (!Lang::ParseRoutes(Site.Source, Tree, Diagnostics)) { return Fail(Error, TEXT("无法读取路由树。")); }
			for (const auto& Row : Tree.Routes)
			{
				if (Row.Span.Line != Edge.SourceLine || FName(*Row.Id) != Edge.Id || FName(*Row.From) != Item->From || Row.bOverride != Item->bOverride) { continue; }
				Site.Span = Row.Span;
				Out.Priority = FName(*Row.Priority);
				break;
			}
		}
		else
		{
			FString Slot, Action;
			Lang::FDocument Doc;
			if (!Item->From.ToString().Split(TEXT("."), &Slot, &Action) || LocalFile(Workspace, FName(*Slot)) != Site.File ||
				!Lang::Parse(Site.Source, Doc, Diagnostics, Site.File)) { return Fail(Error, TEXT("继承或共享动作请在源码中编辑。")); }
			for (const auto& Other : Workspace.Set().Routes)
			{
				if (Other.From != Item->From && Other.Edge.SourceFile == Site.File && Other.Edge.SourceLine == Edge.SourceLine &&
					Other.Edge.Id == Edge.Id) { return Fail(Error, TEXT("该转移由多个动作共用，请在源码中编辑。")); }
			}
			for (const auto& Node : Doc.Nodes)
			{
				if (Node.Kind != Lang::ENodeKind::Transition || Node.Span.Line != Edge.SourceLine || FName(*Node.Name) != Edge.Id) { continue; }
				const auto& Owner = Doc.Nodes[Doc.Nodes[Node.Parent].Parent];
				if (Owner.Kind != Lang::ENodeKind::Action || Owner.Parent != Doc.Root || FName(*Owner.Name) != FName(*Action)) { continue; }
				Site.Span = Node.Span;
				Out.Priority = FName(*Node.Priority);
				Out.Guard = Doc.Slice(Node.GuardSpan); // Keep authored expressions, including library constants.
				break;
			}
		}
		if (!Site.Span.Length) { return Fail(Error, TEXT("模板或通配符转移会影响多个动作，请在源码中编辑。")); }
		Site.bExplicitPriority = !Out.Priority.IsNone();
		if (!Site.bExplicitPriority) { Out.Priority = TEXT("Normal"); }
		return true;
	}

	bool ReadEdge(const FWorkspace& Workspace, FGuid Route, FEdge& Out, FString& Error)
	{
		Error.Reset();
		FSite Site;
		return Locate(Workspace, Route, Site, Out, Error);
	}

	static bool NewSite(const FWorkspace& Workspace, FSite& Site, FString& Error)
	{
		for (const auto& File : Workspace.Set().Dependencies)
		{
			if (File.EndsWith(TEXT(".dtr"))) { Site.File = File; break; }
		}
		if (Site.File.IsEmpty()) { return Fail(Error, TEXT("请先在技能集中指定含 SkillRoutes 的 .dtr 文件。")); }
		Site.Source = Workspace.Draft(Site.File);
		// The validated grammar requires exactly one nested SkillRoutes block. Ignore braces in strings and comments.
		TArray<Lang::FToken> Tokens;
		TArray<Lang::FDiagnostic> Diagnostics;
		if (!Lang::Tokenize(Site.Source, Tokens, Diagnostics)) { return Fail(Error, TEXT("无法读取路由树。")); }
		for (const auto& Token : Tokens)
		{
			if (Token.Is(Lang::ETokenKind::Symbol) && Token.Text == TEXT("}")) { Site.Span = Token.Span; return true; }
		}
		return Fail(Error, TEXT("未找到 SkillRoutes。"));
	}

	static bool Validate(const FWorkspace& Workspace, FEdge& Edge, FString& Error)
	{
		if (!Identifier(Edge.Id.ToString()) || !Reference(Edge.From) || !Reference(Edge.To) || !Reference(Edge.Trigger)
			|| (!Edge.Window.IsNone() && !Identifier(Edge.Window.ToString())) || (!Edge.Fallback.IsNone() && !Reference(Edge.Fallback)))
		{
			return Fail(Error, TEXT("请检查转移标识、起点、终点、触发器和窗口名称。"));
		}
		if (Edge.Priority.IsNone()) { Edge.Priority = TEXT("Normal"); }
		static const FName Priorities[] = { TEXT("Low"), TEXT("Normal"), TEXT("Medium"), TEXT("High"), TEXT("Critical") };
		const FName* Priority = Algo::Find(Priorities, Edge.Priority);
		if (!Priority) { return Fail(Error, TEXT("请选择有效的优先级。")); }
		Edge.Priority = *Priority;

		FString Trigger = Edge.Trigger.ToString();
		const bool bReleased = Trigger.RemoveFromEnd(TEXT(".Released"));
		if (const FName* Logical = Workspace.Set().Inputs.Find(FName(*Trigger)))
		{
			Trigger = Logical->ToString() + (bReleased ? TEXT(".Released") : TEXT(""));
			if (Trigger.Len() >= NAME_SIZE) { return Fail(Error, TEXT("输入名称过长。")); }
			Edge.Trigger = FName(*Trigger);
		}
		else if (Trigger.StartsWith(TEXT("IA_"))) { return Fail(Error, TEXT("技能集未绑定此输入动作。")); }

		TArray<Lang::FToken> Tokens;
		TArray<Lang::FDiagnostic> Diagnostics;
		if (!Lang::Tokenize(Edge.Guard, Tokens, Diagnostics) || Tokens.ContainsByPredicate([](const Lang::FToken& Token)
		{
			using EKind = Lang::ETokenKind;
			return Token.Is(EKind::Newline) || Token.Is(EKind::Comment) || Token.Is(EKind::Bom) ||
				(Token.Is(EKind::Symbol) && (Token.Text == TEXT("{") || Token.Text == TEXT("}")));
		})) { return Fail(Error, TEXT("条件只接受一行表达式，不允许注释或额外语句。")); }
		Edge.Guard.TrimStartAndEndInline();
		return true;
	}

	static FString Statement(const FSite& Site, const FEdge& Edge)
	{
		const bool bLocal = Site.File.EndsWith(TEXT(".dsk"));
		const FString From = Edge.From.ToString();
		const FString Prefix = From.Left(From.Find(TEXT(".")) + 1);
		auto Destination = [&](FName Name)
		{
			FString Value = Name.ToString();
			if (bLocal) { Value.RemoveFromStart(Prefix); }
			return Value;
		};
		FString Row = Edge.Id.ToString();
		if (Site.bOverride) { Row = TEXT("Override ") + From + TEXT(".") + Row; }
		else if (!bLocal) { Row += TEXT(" from ") + From; }
		Row += TEXT(" -> ") + Destination(Edge.To) + TEXT(" on ") + Edge.Trigger.ToString();
		if (!Edge.Window.IsNone()) { Row += TEXT(" within ") + Edge.Window.ToString(); }
		if (!Edge.Guard.IsEmpty()) { Row += TEXT(" when ") + Edge.Guard; }
		if (Site.bExplicitPriority || Edge.Priority != TEXT("Normal")) { Row += TEXT(" priority ") + Edge.Priority.ToString(); }
		if (!Edge.Fallback.IsNone()) { Row += TEXT(" else ") + Destination(Edge.Fallback); }
		return Row;
	}

	bool WriteEdge(FWorkspace& Workspace, FGuid Route, const FEdge& Edge, FString& Error)
	{
		Error.Reset();
		FEdge Target = Edge;
		if (!Validate(Workspace, Target, Error)) { return false; }
		FSite Site;
		if (Route.IsValid())
		{
			FEdge Original;
			if (!Locate(Workspace, Route, Site, Original, Error)) { return false; }
			if (Target.From != Original.From || Target.Id != Original.Id) { return Fail(Error, TEXT("编辑转移时不能更换起点或标识。")); }
			Site.Source = Site.Source.Left(Site.Span.Offset) + Statement(Site, Target) + Site.Source.Mid(Site.Span.End());
		}
		else
		{
			if (Find(Workspace, Target.From, Target.Id)) { return Fail(Error, TEXT("该起点已有同名转移。")); }
			if (!NewSite(Workspace, Site, Error)) { return false; }
			Insert(Site.Source, Site.Span.Offset, TEXT("        ") + Statement(Site, Target), TEXT("    "));
		}

		return Workspace.ApplyDraft(Site.File, MoveTemp(Site.Source), Error, [&](const FWorkspace& Candidate)
		{
			// A condition must round-trip as one expression. Do not let it add a priority or fallback clause.
			const auto* Result = Find(Candidate, Target.From, Target.Id);
			FEdge Actual;
			if (!Result || Result->Edge.SourceFile != Site.File || Result->bOverride != Site.bOverride ||
				!ReadEdge(Candidate, Result->StableId, Actual, Error) || Actual.To != Target.To || Actual.Trigger != Target.Trigger ||
				Actual.Window != Target.Window || Actual.Priority != Target.Priority || Actual.Fallback != Target.Fallback ||
				!Actual.Guard.Equals(Target.Guard, ESearchCase::CaseSensitive))
			{
				return Fail(Error, TEXT("转移未能原样解析，请检查条件表达式或目标状态。"));
			}
			return true;
		});
	}

	static void EraseStatement(FString& Source, Lang::FSpan Span)
	{
		int32 Start = Span.Offset, End = Span.End();
		while (Start > 0 && (Source[Start - 1] == ' ' || Source[Start - 1] == '\t')) { --Start; }
		while (End < Source.Len() && (Source[End] == ' ' || Source[End] == '\t')) { ++End; }
		if ((Start == 0 || Source[Start - 1] == '\r' || Source[Start - 1] == '\n') &&
			End < Source.Len() && (Source[End] == '\r' || Source[End] == '\n'))
		{
			if (Source[End++] == '\r' && End < Source.Len() && Source[End] == '\n') { ++End; }
			Source.RemoveAt(Start, End - Start);
		}
		else { Source.RemoveAt(Span.Offset, Span.Length); } // Keep inline closing braces and comments.
	}

	bool RemoveAction(FWorkspace& Workspace, FName State, FString& Error)
	{
		Error.Reset();
		FString SlotName, ActionName;
		if (!State.ToString().Split(TEXT("."), &SlotName, &ActionName) || !Workspace.FindAction(State))
		{
			return Fail(Error, TEXT("请选择有效的技能动作。宿主状态不能删除。"));
		}
		const FName Slot(*SlotName), Id(*ActionName);
		const auto& Set = Workspace.Set();
		if (Set.Slots.FindChecked(Slot).Entry == Id) { return Fail(Error, TEXT("不能删除入口动作，请先更换技能入口。")); }
		const FString File = LocalFile(Workspace, Slot);
		if (File.IsEmpty()) { return Fail(Error, TEXT("不能删除多个槽位共用的动作。")); }
		const FString Path = Workspace.Root() / File;
		IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
		if (File != FPaths::GetCleanFilename(File) || Disk.IsReadOnly(*Path) || Disk.IsSymlink(*Path) == ESymlinkResult::Symlink)
		{
			return Fail(Error, TEXT("仅可删除本地可写技能文件中的动作。"));
		}
		if (!Workspace.MatchesDisk(File)) { return Fail(Error, TEXT("技能文件已被外部修改，请先核对并重新打开。")); }
		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Diagnostics;
		if (!Lang::Parse(Workspace.Draft(File), Doc, Diagnostics, File)) { return Fail(Error, TEXT("无法定位技能源码。")); }
		const auto* Local = Doc.Nodes.FindByPredicate([&](const Lang::FNode& Node)
		{
			return Node.Parent == Doc.Root && Node.Kind == Lang::ENodeKind::Action && FName(*Node.Name) == Id;
		});
		if (!Local || Local->bOverride || Local->ValueSpan.Length != 0)
		{
			return Fail(Error, TEXT("不能删除模板、继承或覆盖的动作。"));
		}

		auto Connected = [&](FName From, const FDreamSkillTransition& Edge)
		{
			Error = FString::Printf(TEXT("请先断开连接  %s · %s  (%s:%d)"), *From.ToString(), *Edge.Id.ToString(), *Edge.SourceFile, Edge.SourceLine);
			return false;
		};
		for (const auto& Route : Set.Routes)
		{
			if (Route.Edge.SourceFile.EndsWith(TEXT(".dtr")) &&
				(Route.From == State || Route.Edge.Target == State || Route.Edge.Fallback == State))
			{
				return Connected(Route.From, Route.Edge);
			}
		}
		// An external override can hide a reference that still exists in the authored skill.
		for (const auto& Pair : Set.Slots)
		{
			for (const auto& Action : Pair.Value.Actions)
			{
				if (Pair.Key == Slot && Action.Id == Id) { continue; }
				for (const auto& Edge : Action.Transitions)
				{
					if (Edge.Target == State || Edge.Fallback == State || (Pair.Key == Slot && (Edge.Target == Id || Edge.Fallback == Id)))
					{
						return Connected(FName(*(Pair.Key.ToString() + TEXT(".") + Action.Id.ToString())), Edge);
					}
				}
			}
		}
		TArray<FName> Expected = Workspace.States();
		Expected.Remove(State);
		EraseStatement(Doc.Source, Local->Span);
		return Workspace.ApplyDraft(File, MoveTemp(Doc.Source), Error, [&](const FWorkspace& Candidate)
		{
			return Candidate.States() == Expected || Fail(Error, TEXT("该动作被其他技能继承，删除会影响多个节点。"));
		});
	}

	bool RemoveEdge(FWorkspace& Workspace, FGuid Route, FString& Error)
	{
		Error.Reset();
		FSite Site;
		FEdge Original;
		if (!Locate(Workspace, Route, Site, Original, Error)) { return false; }
		EraseStatement(Site.Source, Site.Span);
		return Workspace.ApplyDraft(Site.File, MoveTemp(Site.Source), Error, [&](const FWorkspace& Candidate)
		{
			const auto* Remaining = Find(Candidate, Original.From, Original.Id);
			// Removing an override must expose the original inner transition again.
			return (Site.bOverride ? Remaining && !Remaining->bOverride : !Remaining) || Fail(Error, TEXT("删除后转移状态不符合预期。"));
		});
	}
}
