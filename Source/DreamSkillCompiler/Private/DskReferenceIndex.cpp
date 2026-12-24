// Copyright DreamMoon. All Rights Reserved.

#include "DskReferenceIndex.h"
#include "DskExpand.h"
#include "Algo/BinarySearch.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Compiler::RefIndex
{
	using namespace Lang;
	using FSite = FReferenceSite;
	using FSymbols = TMap<FString, FSite>;

	static FSite Site(const FString& File, FSpan Span)
	{
		return {File, Span.Line, Span.Column, FMath::Max(Span.Length, 1)};
	}

	static FString InFolder(const FString& Owner, FString Child)
	{
		FPaths::NormalizeFilename(Child);
		if (Child.IsEmpty() || Child.Contains(TEXT(":")) || !FPaths::IsRelative(Child)
			|| !FPaths::CollapseRelativeDirectories(Child) || Child.StartsWith(TEXT("../"))) { return {}; }
		const FString Folder = FPaths::GetPath(Owner);
		return Folder.IsEmpty() ? Child : Folder / Child;
	}

	// Bound each search to a parsed node or route. Never scan neighbouring declarations or comments.
	struct FWords
	{
		TArray<const FToken*, TInlineAllocator<12>> Tokens;
		FWords(const TArray<FToken>& Source, FSpan Range)
		{
			const int32 Start = Algo::LowerBoundBy(Source, Range.Offset, [](const FToken& T) { return T.Span.Offset; });
			for (int32 I = Start; I < Source.Num() && Source[I].Span.Offset < Range.End(); ++I)
			{
				if (!Source[I].IsTrivia() && !Source[I].Is(ETokenKind::Newline)) { Tokens.Add(&Source[I]); }
			}
		}
		bool At(int32 I, const TCHAR* Value) const { return Tokens.IsValidIndex(I) && Tokens[I]->Text == Value; }
		int32 After(const TCHAR* Value, int32 Start = 0) const
		{
			for (int32 I = Start; I < Tokens.Num(); ++I)
			{
				if (At(I, Value) && !Tokens[I]->Is(ETokenKind::String)) { return I + 1; }
			}
			return INDEX_NONE;
		}
		FSpan Span(int32 I, int32 Count = 1) const
		{
			if (!Tokens.IsValidIndex(I)) { return {}; }
			FSpan Result = Tokens[I]->Span;
			if (Tokens.IsValidIndex(I + Count - 1)) { Result.Length = Tokens[I + Count - 1]->Span.End() - Result.Offset; }
			return Result;
		}
	};

	struct FSource
	{
		FDocument Text;
		FDocument Expanded;
		TMap<FString, FString> Imports;
		FString Parent;

		const FNode* Original(FSpan Span) const
		{
			const int32 I = Algo::LowerBoundBy(Text.Nodes, Span.Offset, [](const FNode& N) { return N.Span.Offset; });
			return Text.Nodes.IsValidIndex(I) && Text.Nodes[I].Span.Offset == Span.Offset ? &Text.Nodes[I] : nullptr;
		}

		const FNode* Member(const FString& Name) const
		{
			for (int32 I : Text.Nodes[Text.Root].Children)
			{
				if (Text.Nodes[I].Name == Name) { return &Text.Nodes[I]; }
			}
			return nullptr;
		}
	};

	struct FBuilder
	{
		TArray<FSourceReference>& Rows;
		TMap<FString, TSet<FString>>& Impacts;
		TMap<FString, FSource> Sources;
		FSymbols Roots;

		FBuilder(TArray<FSourceReference>& InRows, TMap<FString, TSet<FString>>& InImpacts)
			: Rows(InRows), Impacts(InImpacts) {}

		void Declare(const TCHAR* Kind, const FString& Name, const FSite& Position)
		{
			Rows.Add(FSourceReference{Kind, Name, Position, Position, {}, true});
		}

		void Link(const TCHAR* Kind, const FString& Name, const FSite& Target, const FSite& Use, const FString& Set = {})
		{
			if (!Name.IsEmpty() && !Use.File.IsEmpty()) { Rows.Add(FSourceReference{Kind, Name, Target, Use, Set, false}); }
		}

		void Read(const FString& File, const FString& Body)
		{
			const FString Ext = FPaths::GetExtension(File).ToLower();
			if (Ext != TEXT("dsk") && Ext != TEXT("dsks") && Ext != TEXT("dskl")) { return; }
			FSource Source;
			TArray<FDiagnostic> Issues;
			if (!Parse(Body, Source.Text, Issues, File)) { return; }
			const auto& Doc = Source.Text;
			const auto& Header = Doc.Nodes[Doc.Root];
			if (Header.Name != FPaths::GetBaseFilename(File)) { return; }
			const FSite Position = Site(File, Header.NameSpan);
			Declare(*Header.Keyword, Header.Name, Position);
			Roots.Add(File, Position);
			if (!Header.Base.IsEmpty()) { Source.Parent = InFolder(File, Header.Base + TEXT(".") + Ext); }
			for (int32 I : Doc.Imports)
			{
				const FNode& Node = Doc.Nodes[I];
				Source.Imports.Add(Node.Name, InFolder(File, Node.ImportPath));
			}
			Sources.Add(File, MoveTemp(Source));
		}

		// Expand only the lexical closure. Passing unrelated folders to Expand would make same-named bases ambiguous.
		void Gather(const FString& File, TMap<FString, FDocument>& Docs, int32 Depth = 0) const
		{
			const FSource* Child = Sources.Find(File);
			if (!Child || Docs.Contains(File) || Depth > 64) { return; }
			Docs.Add(File, Child->Text);
			for (const auto& Pair : Child->Imports) { Gather(Pair.Value, Docs, Depth + 1); }
			if (!Child->Parent.IsEmpty()) { Gather(Child->Parent, Docs, Depth + 1); }
		}

		void Reach(const FString& File, const FString& Set, int32 Depth = 0)
		{
			if (File.IsEmpty() || Set.IsEmpty() || Depth > 64) { return; }
			auto& Affected = Impacts.FindOrAdd(File);
			if (Affected.Contains(Set)) { return; }
			Affected.Add(Set);
			if (const auto* Child = Sources.Find(File))
			{
				for (const auto& Pair : Child->Imports) { Reach(Pair.Value, Set, Depth + 1); }
				Reach(Child->Parent, Set, Depth + 1);
			}
		}

		void Symbols(const FSource& Source)
		{
			const auto& Doc = Source.Text;
			const auto& Header = Doc.Nodes[Doc.Root];
			for (int32 I : Doc.Imports)
			{
				const FNode& Import = Doc.Nodes[I];
				Declare(TEXT("Alias"), Import.Name, Site(Doc.FilePath, Import.NameSpan));
				Link(TEXT("Import"), Import.ImportPath, Roots.FindRef(Source.Imports.FindRef(Import.Name)), Site(Doc.FilePath, Import.ValueSpan));
			}
			if (!Header.Base.IsEmpty())
			{
				const FWords W(Doc.Tokens, Header.HeaderSpan);
				Link(TEXT("Base"), Header.Base, Roots.FindRef(Source.Parent), Site(Doc.FilePath, W.Span(W.After(TEXT(":")))));
			}
			for (int32 I : Header.Children)
			{
				const auto& N = Doc.Nodes[I];
				const FSite Here = Site(Doc.FilePath, N.NameSpan);
				const TCHAR* Type = N.Kind == ENodeKind::Template ? TEXT("Template") :
					N.Kind == ENodeKind::Constant ? TEXT("Constant") : *N.Keyword;
				Declare(Type, Header.Name + TEXT(".") + N.Name, Here);
				if (!N.bOverride) { continue; }
				FSite Original;
				const auto* Ancestor = Sources.Find(Source.Parent);
				for (int32 Depth = 0; Ancestor && Depth < 64 && Ancestor != &Source; ++Depth)
				{
					if (const auto* Base = Ancestor->Member(N.Name))
					{
						if (Base->Kind == N.Kind) { Original = Site(Ancestor->Text.FilePath, Base->NameSpan); }
						break;
					}
					Ancestor = Sources.Find(Ancestor->Parent);
				}
				Link(TEXT("Override"), Header.Base + TEXT(".") + N.Name, Original, Here);
			}
			for (const auto& N : Doc.Nodes)
			{
				if (N.Kind == ENodeKind::Import || N.Kind == ENodeKind::Template) { continue; }
				const FSpan Range = N.Kind == ENodeKind::Transition ? N.GuardSpan : N.ValueSpan;
				if (!Range.Length) { continue; }
				const FWords W(Doc.Tokens, Range);
				for (int32 I = 0; I < W.Tokens.Num(); ++I)
				{
					const auto& Token = *W.Tokens[I];
					if (!Token.Is(ETokenKind::Identifier) || W.At(I - 1, TEXT(".")) || W.At(I - 1, TEXT("@")) || W.At(I + 1, TEXT("="))) { continue; }
					const auto* Alias = Source.Imports.Find(Token.Text);
					const bool bQualified = W.At(I + 1, TEXT(".")) && W.Tokens.IsValidIndex(I + 2);
					if (bQualified != (Alias != nullptr)) { continue; }
					const auto* Owner = Alias ? Sources.Find(*Alias) : &Source;
					const int32 Last = I + (bQualified ? 2 : 0);
					const auto& Key = W.Tokens[Last]->Text;
					const FNode* Decl = Owner && Owner->Text.Nodes[Owner->Text.Root].Kind == ENodeKind::Library ? Owner->Member(Key) : nullptr;
					const bool bTemplate = W.At(Last + 1, TEXT("(")) && I == 0 && (N.Kind == ENodeKind::Action ||
						N.Kind == ENodeKind::Hit || N.Kind == ENodeKind::Projectile || N.Kind == ENodeKind::Include);
					if ((!Decl && !Alias) || (Decl && Decl->Kind != (bTemplate ? ENodeKind::Template : ENodeKind::Constant))) { continue; }
					Link(bTemplate ? TEXT("Template") : TEXT("Constant"), bQualified ? Token.Text + TEXT(".") + Key : Key,
						Decl ? Site(Owner->Text.FilePath, Decl->NameSpan) : FSite(), Site(Doc.FilePath, W.Span(I, Last - I + 1)));
				}
			}
		}

		void Index()
		{
			for (auto& Pair : Sources)
			{
				Symbols(Pair.Value);
				if (Pair.Key.EndsWith(TEXT(".dskl"))) { continue; }
				TMap<FString, FDocument> Docs;
				Gather(Pair.Key, Docs);
				TArray<FIssue> Issues;
				if (!Expand(Docs, Pair.Key, Pair.Value.Expanded, Issues))
				{
					// Keep direct source navigation usable for syntactically valid drafts.
					Pair.Value.Expanded = Pair.Value.Text;
				}
				if (Pair.Key.EndsWith(TEXT(".dsks"))) { Reach(Pair.Key, Pair.Key); }
			}
		}
	};

	static FString PositionKey(const FSite& Site)
	{
		return FString::Printf(TEXT("%s:%d:%d"), *Site.File, Site.Line, Site.Column);
	}
}

namespace UE::DreamSkill::Compiler
{
	FString FReferenceIndex::Relative(const FString& File) const
	{
		if (File.IsEmpty()) { return {}; }
		FString Path = FPaths::ConvertRelativePathToFull(SourceRoot, File);
		FPaths::NormalizeFilename(Path);
		if (!FPaths::IsUnderDirectory(Path, SourceRoot) || !FPaths::MakePathRelativeTo(Path, *(SourceRoot + TEXT("/")))) { return {}; }
		return Path;
	}

	void FReferenceIndex::Build(const FString& Root, const TMap<FString, FString>& Files)
	{
		References.Reset();
		Impacts.Reset();
		SourceRoot = FPaths::ConvertRelativePathToFull(Root);
		FPaths::NormalizeDirectoryName(SourceRoot);
		RefIndex::FBuilder Builder(References, Impacts);
		TArray<FString> Names;
		Files.GetKeys(Names);
		Names.Sort();
		for (const auto& Name : Names)
		{
			const FString Path = Relative(Name);
			if (!Path.IsEmpty()) { Builder.Read(Path, Files.FindChecked(Name)); }
		}
		Builder.Index();
		References.Sort([](const auto& A, const auto& B)
		{
			if (A.Use.File != B.Use.File) { return A.Use.File < B.Use.File; }
			if (A.Use.Line != B.Use.Line) { return A.Use.Line < B.Use.Line; }
			if (A.Use.Column != B.Use.Column) { return A.Use.Column < B.Use.Column; }
			if (A.Kind != B.Kind) { return A.Kind < B.Kind; }
			if (A.Symbol != B.Symbol) { return A.Symbol < B.Symbol; }
			if (A.Set != B.Set) { return A.Set < B.Set; }
			if (A.Definition.File != B.Definition.File) { return A.Definition.File < B.Definition.File; }
			if (A.Definition.Line != B.Definition.Line) { return A.Definition.Line < B.Definition.Line; }
			return A.Definition.Column < B.Definition.Column;
		});
	}

	TArray<FString> FReferenceIndex::AffectedSets(const FString& File) const
	{
		TArray<FString> Result;
		if (const auto* Values = Impacts.Find(Relative(File))) { Result = Values->Array(); Result.Sort(); }
		return Result;
	}

	TArray<FSourceReference> FReferenceIndex::Find(const FString& Query, const FString& File, int32 Line, int32 Column) const
	{
		const FString Path = Relative(File);
		TArray<FSourceReference> Matches;
		if (!File.IsEmpty() && Path.IsEmpty()) { return Matches; }
		auto At = [&](const FReferenceSite& Position)
		{
			return !Position.File.IsEmpty() && (Path.IsEmpty() || Position.File == Path)
				&& (Line <= 0 || (Position.Line == Line && (Column <= 0 ||
					(Column >= Position.Column && Column < Position.Column + Position.Length))));
		};
		TSet<FString> Targets;
		if (Line > 0)
		{
			for (const auto& Row : References)
			{
				if (At(Row.Use) && !Row.Definition.File.IsEmpty()) { Targets.Add(RefIndex::PositionKey(Row.Definition)); }
			}
		}
		for (const auto& Row : References)
		{
			if (!At(Row.Use) && !At(Row.Definition) &&
				(Targets.IsEmpty() || !Targets.Contains(RefIndex::PositionKey(Row.Definition)))) { continue; }
			if (!Query.IsEmpty() && !Row.Kind.Contains(Query) && !Row.Symbol.Contains(Query) &&
				!Row.Definition.File.Contains(Query) && !Row.Use.File.Contains(Query) && !Row.Set.Contains(Query)) { continue; }
			Matches.Add(Row);
		}
		return Matches;
	}
}
