// Copyright DreamMoon. All Rights Reserved.

#include "DskExpand.h"

#include "DskExpandContext.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Compiler::Expansion
{
	void FContext::Line(int32 Depth, const FString& Content, FRef Origin, FRef Definition)
	{
		Text += FString::ChrN(Depth * 4, TEXT(' ')) + Content + TEXT("\n");
		Origins.Add({Origin, Definition});
	}

	bool FContext::Emit(FRef Source, int32 Depth, const FBindings& Bindings, FRef Call)
	{
		const FNode& Node = *Source.Node;
		if (Depth > 96 || Origins.Num() >= 65536 || Text.Len() > 16 * 1024 * 1024)
		{
			return Fail(Source, TEXT("DSK1215"), TEXT("Expanded definition exceeds the nesting or size limit."));
		}
		if (Node.bOverride && Node.Parent != Source.Doc->Root)
		{
			return Fail(Source, TEXT("DSK1208"), TEXT("Override replaces a complete inherited member."));
		}
		const FRef Site = Call ? Call : Source;
		const bool bInclude = Node.Kind == ENodeKind::Include;
		const bool bDefinition = Node.Kind == ENodeKind::Action || Node.Kind == ENodeKind::Hit || Node.Kind == ENodeKind::Projectile;
		if (bInclude || (bDefinition && Node.ValueSpan.Length))
		{
			FRef Template;
			FBindings Arguments;
			if (!Bind(Source, bInclude ? FString(TEXT("Tracks")) : Node.Keyword, Bindings, Template, Arguments)) return false;
			if (Active.Contains(Template.Node) || Active.Num() >= 96)
			{
				return Fail(Source, TEXT("DSK1216"), TEXT("Recursive or excessively deep template expansion."), Node.ValueSpan);
			}
			Active.Add(Template.Node);
			ON_SCOPE_EXIT { Active.Remove(Template.Node); };
			if (!bInclude) Line(Depth, Node.Keyword + TEXT(" ") + Node.Name + TEXT(" {"), Site, Template);
			for (int32 Child : Template.Node->Children)
			{
				if (!Emit(Template.Child(Child), Depth + !bInclude, Arguments, Site)) return false;
			}
			if (!bInclude) Text += FString::ChrN(Depth * 4, TEXT(' ')) + TEXT("}\n");
			return true;
		}

		FString Header = Source.Doc->Slice(Node.HeaderSpan);
		FRef Definition = Call ? Source : FRef{};
		// Only rewrite expression positions. Leave declaration names, transition targets,
		// track verbs, authored marker references and unrelated tokens alone.
		const FSpan Range = Node.Kind == ENodeKind::Transition ? Node.GuardSpan : Node.ValueSpan;
		if (Range.Length)
		{
			FValue Value;
			if (!Rewrite(Source, Range, Bindings, Value, Definition)) return false;
			const int32 Offset = Range.Offset - Node.HeaderSpan.Offset;
			Header = Header.Left(Offset) + Value.Text + Header.Mid(Offset + Range.Length);
		}
		if (Node.bOverride)
		{
			Header.RemoveFromStart(TEXT("Override"), ESearchCase::CaseSensitive);
			Header.TrimStartInline();
		}
		const bool bBlock = bDefinition || Node.Kind == ENodeKind::Group || Node.Kind == ENodeKind::Timeline || Node.Kind == ENodeKind::Handler;
		if (bBlock) Header += TEXT(" {");
		Line(Depth, Header, Site, Definition);
		for (int32 Child : Node.Children)
		{
			if (!Emit(Source.Child(Child), Depth + 1, Bindings, Call)) return false;
		}
		if (bBlock) Text += FString::ChrN(Depth * 4, TEXT(' ')) + TEXT("}\n");
		return true;
	}

	bool FContext::Build(FRef Root, FDocument& Out)
	{
		TArray<FRef> Declarations;
		if (!Members(Root, Declarations)) return false;
		for (const auto& Pair : Imports)
		{
			const FDocument& Doc = *Pair.Key;
			if (Doc.Nodes[Doc.Root].Kind != ENodeKind::Library) continue;
			for (int32 Child : Doc.Nodes[Doc.Root].Children)
			{
				const FNode& Member = Doc.Nodes[Child];
				FValue Value;
				if (Member.Kind == ENodeKind::Constant && !Constant({&Doc, &Member}, Value)) return false;
			}
		}

		const FString& Path = Paths.FindChecked(Root.Doc);
		FDocument Result;
		if (Root.Node->Kind == ENodeKind::Library)
		{
			// Templates are definitions until invoked. They do not instantiate standalone assets.
			Result = *Root.Doc;
			Result.FilePath = Path;
			for (FNode& Node : Result.Nodes)
			{
				Node.OriginFile = Path;
				Node.OriginSpan = Node.Span;
			}
		}
		else
		{
			Line(0, Root.Node->Keyword + TEXT(" ") + Root.Node->Name + TEXT(" {"), Root);
			for (FRef Member : Declarations)
			{
				if (!Emit(Member, 1, {})) return false;
			}
			Text += TEXT("}\n");
			TArray<FDiagnostic> Errors;
			if (!Parse(Text, Result, Errors, Path))
			{
				for (const FDiagnostic& Error : Errors) Fail(Root, TEXT("DSK1217"), TEXT("Invalid expansion: ") + Error.Message);
				return false;
			}
			// Emission and parsing are both preorder. Reject shape changes instead of attributing
			// diagnostics to an unrelated source statement.
			if (Origins.Num() != Result.Nodes.Num()) return Fail(Root, TEXT("DSK1217"), TEXT("Expansion changed the expected node count."));
			for (int32 I = 0; I < Result.Nodes.Num(); ++I)
			{
				FNode& Node = Result.Nodes[I];
				const FOrigin& Origin = Origins[I];
				Node.OriginFile = Paths.FindChecked(Origin.Site.Doc);
				Node.OriginSpan = Origin.Site.Node->Span;
				if (Origin.Definition)
				{
					Node.DefinitionFile = Paths.FindChecked(Origin.Definition.Doc);
					Node.DefinitionSpan = Origin.Definition.Node->Span;
				}
			}
		}
		Out = MoveTemp(Result);
		return true;
	}
}

namespace UE::DreamSkill::Compiler
{
	bool Expand(const TMap<FString, Lang::FDocument>& Documents, const FString& File, Lang::FDocument& Out, TArray<FIssue>& Issues)
	{
		const Lang::FDocument* Doc = Documents.Find(File);
		if (!Doc || !Doc->Nodes.IsValidIndex(Doc->Root))
		{
			Issues.Add(FIssue{File, {TEXT("DSK1200"), TEXT("No parsed skill document at this path."), {}}});
			return false;
		}
		Expansion::FContext Context(Documents, Issues);
		return Context.Build({Doc, &Doc->Nodes[Doc->Root]}, Out);
	}
}
