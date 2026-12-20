// Copyright DreamMoon. All Rights Reserved.

#include "DskBatch.h"

namespace UE::DreamSkill::Editor::Batch
{
	using namespace Lang;

	namespace
	{
		struct FRename
		{
			FString Slot, Action, Name;
			bool bSlot = false;

			FName Map(FName Original) const
			{
				FString Left, Right;
				if (!Original.ToString().Split(TEXT("."), &Left, &Right) || !Left.Equals(Slot, ESearchCase::IgnoreCase)) { return Original; }
				if (bSlot) { return FName(*(Name + TEXT(".") + Right)); }
				return Right.Equals(Action, ESearchCase::IgnoreCase) ? FName(*(Slot + TEXT(".") + Name)) : Original;
			}

			bool SameGraph(const FWorkspace& Before, const FWorkspace& After) const
			{
				const auto& Old = Before.Set();
				const auto& New = After.Set();
				if (Old.Routes.Num() != New.Routes.Num() || Old.Slots.Num() != New.Slots.Num()) { return false; }
				for (const auto& Pair : Old.Slots)
				{
					const bool bOwner = Pair.Key == FName(*Slot);
					const auto* Skill = New.Slots.Find(bOwner && bSlot ? FName(*Name) : Pair.Key);
					const bool bEntry = bOwner && !bSlot && Pair.Value.Entry == FName(*Action);
					if (!Skill || Skill->SkillId != Pair.Value.SkillId || Skill->Entry != (bEntry ? FName(*Name) : Pair.Value.Entry)
						|| Pair.Value.Actions.Num() != Skill->Actions.Num()) { return false; }
					for (const auto& Item : Pair.Value.Actions)
					{
						const bool bRename = bOwner && !bSlot && Item.Id == FName(*Action);
						if (!Skill->FindAction(bRename ? FName(*Name) : Item.Id)) { return false; }
					}
				}
				for (const auto& Route : Old.Routes)
				{
					const FName From = Map(Route.From);
					const auto* Found = New.Routes.FindByPredicate([&](const FDreamSkillRoute& Candidate)
					{
						return Candidate.From == From && Candidate.Edge.Id == Route.Edge.Id;
					});
					if (!Found || Found->bOverride != Route.bOverride || Found->Edge.Target != Map(Route.Edge.Target)
						|| Found->Edge.Fallback != Map(Route.Edge.Fallback) || Found->Edge.Trigger != Route.Edge.Trigger
						|| Found->Edge.Window != Route.Edge.Window || Found->Edge.Guard != Route.Edge.Guard) { return false; }
				}
				return true;
			}
		};

		// Route spans come from the parser. Only the source, destination and fallback are states.
		// Never search and replace a trigger, guard, window, edge ID, string or comment.
		struct FReferences
		{
			const FRename& Edit;
			TArray<FSpan> Sites;

			void Route(const TArray<FToken>& Tokens, FSpan Span, bool bTree, bool bOverride, bool bLocal, bool bFallback)
			{
				TArray<const FToken*> Row;
				for (const auto& Token : Tokens)
				{
					if (Token.Span.Offset >= Span.End()) { break; }
					if (Token.Span.Offset >= Span.Offset && !Token.IsTrivia() && !Token.Is(ETokenKind::Newline)) { Row.Add(&Token); }
				}
				auto Reference = [&](int32 Index)
				{
					if (!Row.IsValidIndex(Index)) { return; }
					const auto* First = Row[Index];
					if (Row.IsValidIndex(Index + 2) && Row[Index + 1]->Text == TEXT("."))
					{
						const auto* Second = Row[Index + 2];
						if (!Second->Is(ETokenKind::Identifier) || !First->Text.Equals(Edit.Slot, ESearchCase::IgnoreCase)) { return; }
						if (Edit.bSlot) { Sites.Add(First->Span); }
						else if (Second->Text.Equals(Edit.Action, ESearchCase::IgnoreCase)) { Sites.Add(Second->Span); }
					}
					else if (bLocal && !Edit.bSlot && First->Text.Equals(Edit.Action, ESearchCase::IgnoreCase)) { Sites.Add(First->Span); }
				};
				if (bTree) { Reference(bOverride ? 1 : 2); }
				const int32 Arrow = Row.IndexOfByPredicate([](const FToken* Token) { return Token->Text == TEXT("->"); });
				if (Arrow != INDEX_NONE) { Reference(Arrow + 1); }
				if (bFallback)
				{
					const int32 Count = Row.Num();
					Reference(Count >= 3 && Row[Count - 2]->Text == TEXT(".") ? Count - 3 : Count - 1);
				}
			}
		};
	}

	bool Rename(FWorkspace& Doc, FName Source, const FString& Name, bool bSlot, FName& Result, FString& Error)
	{
		auto Fail = [&](const TCHAR* Reason) { Error = Reason; return false; };
		FRename Edit;
		if (!Doc.FindAction(Source) || !Source.ToString().Split(TEXT("."), &Edit.Slot, &Edit.Action))
		{
			return Fail(TEXT("请选择有效动作。"));
		}
		TArray<FToken> Tokens;
		TArray<FDiagnostic> Diagnostics;
		if (Name.IsEmpty() || Name.Len() >= NAME_SIZE || !Tokenize(Name, Tokens, Diagnostics) || Tokens.Num() != 2
			|| !Tokens[0].Is(ETokenKind::Identifier) || FName(*Name).IsNone() || FName(*Name) == TEXT("End"))
		{
			return Fail(TEXT("请输入单个合法标识符，不能使用 None 或 End。"));
		}
		Edit.Name = Name;
		Edit.bSlot = bSlot;
		const auto& Set = Doc.Set();
		const auto& Owner = Set.Slots.FindChecked(FName(*Edit.Slot));
		if (bSlot ? Set.Slots.Contains(FName(*Name)) : Owner.FindAction(FName(*Name)) != nullptr)
		{
			return Fail(TEXT("同名槽位或动作已存在，名称不区分大小写。"));
		}
		for (const auto& Item : Owner.Actions)
		{
			if ((bSlot ? Item.Id.ToString().Len() : Edit.Slot.Len()) + Name.Len() + 1 >= NAME_SIZE)
			{
				return Fail(TEXT("重命名后的状态路径过长。"));
			}
		}

		TMap<FString, FString> Changes;
		FString Focus;
		int32 Declarations = 0;
		for (const FString& File : Set.Dependencies)
		{
			FDocument Parsed;
			FReferences Refs{Edit, {}};
			const bool bOwner = File.Equals(Owner.SkillId.ToString() + TEXT(".dsk"), ESearchCase::IgnoreCase);
			if (File.EndsWith(TEXT(".dtr")))
			{
				FRouteDocument Tree;
				Parsed.Source = Doc.Draft(File);
				if (!ParseRoutes(Parsed.Source, Tree, Diagnostics) || !Tokenize(Parsed.Source, Parsed.Tokens, Diagnostics))
				{
					return Fail(TEXT("无法读取路由树。"));
				}
				for (const auto& Row : Tree.Routes)
				{
					Refs.Route(Parsed.Tokens, Row.Span, true, Row.bOverride, false, !Row.Fallback.IsEmpty());
				}
			}
			else if (File.EndsWith(TEXT(".dsk")) || File.EndsWith(TEXT(".dsks")))
			{
				if (!Parse(Doc.Draft(File), Parsed, Diagnostics, File)) { return Fail(TEXT("无法解析技能源码。")); }
				for (const auto& Node : Parsed.Nodes)
				{
					if (Node.Kind == ENodeKind::Transition)
					{
						Refs.Route(Parsed.Tokens, Node.Span, false, false, bOwner, !Node.Fallback.IsEmpty());
					}
					if (!bSlot && bOwner && Node.Parent == Parsed.Root)
					{
						if (Node.Kind == ENodeKind::Field && Node.Name == TEXT("Entry")
							&& Parsed.Slice(Node.ValueSpan).Equals(Edit.Action, ESearchCase::IgnoreCase)) { Refs.Sites.Add(Node.ValueSpan); }
						if (Node.Kind == ENodeKind::Action && Node.Name.Equals(Edit.Action, ESearchCase::IgnoreCase))
						{
							if (Node.bOverride || Node.ValueSpan.Length) { return Fail(TEXT("模板和覆盖动作请在源码中改名。")); }
							Refs.Sites.Add(Node.NameSpan);
							++Declarations;
							Focus = File;
						}
					}
					if (bSlot && File.EndsWith(TEXT(".dsks")) && Node.Kind == ENodeKind::Field
						&& Parsed.Nodes[Node.Parent].Name == TEXT("Skills") && Node.Name.Equals(Edit.Slot, ESearchCase::IgnoreCase))
					{
						Refs.Sites.Add(Node.NameSpan);
						++Declarations;
						Focus = File;
					}
				}
			}
			if (Refs.Sites.IsEmpty()) { continue; }
			Refs.Sites.Sort([](const FSpan& A, const FSpan& B) { return A.Offset > B.Offset; });
			for (const auto& Span : Refs.Sites)
			{
				Parsed.Source.RemoveAt(Span.Offset, Span.Length, EAllowShrinking::No);
				Parsed.Source.InsertAt(Span.Offset, Name);
			}
			Changes.Add(File, MoveTemp(Parsed.Source));
		}
		if (Declarations != 1) { return Fail(TEXT("无法定位唯一本地声明，请在源码中处理继承或共享定义。")); }
		if (!Doc.ApplyDrafts(MoveTemp(Changes), Focus, Error, [&](const FWorkspace& Candidate)
		{
			return Edit.SameGraph(Doc, Candidate) || Fail(TEXT("重命名会改变其他动作、入口或路由，请先拆分共享定义。"));
		})) { return false; }
		Result = Edit.Map(Source);
		return true;
	}
}
