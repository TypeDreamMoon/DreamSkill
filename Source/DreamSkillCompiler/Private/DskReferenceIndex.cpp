// Copyright DreamMoon. All Rights Reserved.

#include "DskReferenceIndex.h"
#include "DskExpand.h"
#include "Algo/BinarySearch.h"
#include "Algo/Unique.h"
#include "Misc/Paths.h"
#if DSK_WITH_STAGE
#include "DreamStageText/StageLexer.h"
#endif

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

		const FDocument& Effective() const { return Expanded.Root == INDEX_NONE ? Text : Expanded; }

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

	struct FStageSource
	{
		FSymbols Shots;
		TArray<TPair<FString, FSite>> Roles;
	};

	struct FRouteSource
	{
		FRouteDocument Tree;
		TArray<FToken> Tokens;
	};

	void ReadCaseSites(const FString& File, const FString& Text,
		TFunctionRef<void(const TCHAR*, const FString&, const FReferenceSite&, const FString&)> Visit);

	struct FCaseUse
	{
		FString Kind, Value;
		FSite Position;
		FString From;
	};

	struct FCaseSuite
	{
		FSymbols Sets;
		TArray<FCaseUse> Uses;
	};

	struct FSetScope
	{
		FString File;
		FSymbols Slots, Actions, Roles, Inputs, Channels, Windows, Edges;
		TMap<FString, const FDocument*> Skills;
		FString Tree;
		TSet<FString> Replaced;
	};

	struct FBuilder
	{
		TArray<FSourceReference>& Rows;
		TMap<FString, TSet<FString>>& Impacts;
		TMap<FString, FSource> Sources;
		FSymbols Roots;
		TMap<FString, FRouteSource> Routes;
		TMap<FString, FStageSource> Stages;
		TMap<FString, TArray<TSharedRef<FCaseSuite>>> Cases;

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

		void ReadStage(const FString& File, const FString& Body)
		{
#if DSK_WITH_STAGE
			using namespace ::DreamStage::Syntax;
			const FDnaSourceText Input(File, Body);
			FDnaScanResult Scan;
			FDnaDiagnosticSink Errors;
			ScanDnaLines(Input, Scan, Errors);
			auto& Stage = Stages.Add(File);
			FString Group;
			TArray<TPair<FString, FSite>> Cuts;
			for (const auto& Line : Scan.Lines)
			{
				if (Line.IsFloating()) { continue; }
				TArray<FDnaToken> Tokens;
				TokenizeDnaSegment(Input, Line.Span.Offset, Line.Span.Length, Tokens, Errors);
				if (Tokens.Num() < 2) { continue; }
				auto At = [&](int32 I)
				{
					const auto& Span = Tokens[I].Span;
					return FSite{File, Span.Line, Span.Column, Span.Length};
				};
				if (Line.IndentLevel == 0 && Tokens[0].IsWord(TEXT("stage")) && Tokens.Num() >= 3)
				{
					Roots.Add(File, At(1));
					Declare(TEXT("Stage"), Tokens[1].Text, At(1));
				}
				if (Line.IndentLevel == 1) { Group = Tokens[0].Text; }
				if (Line.IndentLevel != 2) { continue; }
				if (Group == TEXT("shots"))
				{
					Stage.Shots.Add(Tokens[0].Text.ToLower(), At(0));
					Declare(TEXT("Shot"), Tokens[0].Text, At(0));
					for (int32 I = 1; I + 2 < Tokens.Num(); ++I)
					{
						if (Tokens[I].IsWord(TEXT("of")) || Tokens[I].IsWord(TEXT("look")))
						{
							Stage.Roles.Emplace(Tokens[I + 1].Text, At(I + 1));
						}
					}
				}
				else if (Group == TEXT("anim") || Group == TEXT("audio") || Group == TEXT("vfx")
					|| Group == TEXT("sequence") || Group == TEXT("blocking"))
				{
					// Skip the time/range prefix; only inspect roles and assets in track argument positions.
					int32 Verb = 0;
					while (Verb < Tokens.Num() && !Tokens[Verb].Is(EDnaTokenKind::Identifier)) { ++Verb; }
					if (Verb + 2 >= Tokens.Num()) { continue; }
					const auto& Op = Tokens[Verb];
					int32 I = Verb + 1;
					if (Group == TEXT("blocking"))
					{
						if (Op.IsWord(TEXT("move")) || Op.IsWord(TEXT("look")) || Op.IsWord(TEXT("face")))
						{
							Stage.Roles.Emplace(Tokens[I].Text, At(I));
							if (I + 3 < Tokens.Num() && !Op.IsWord(TEXT("move"))) { Stage.Roles.Emplace(Tokens[I + 2].Text, At(I + 2)); }
						}
						continue;
					}
					if (!Op.IsWord(TEXT("montage")) && !Op.IsWord(TEXT("play")) && !Op.IsWord(TEXT("sound"))
						&& !Op.IsWord(TEXT("music")) && !Op.IsWord(TEXT("spawn"))) { continue; }
					auto Asset = At(I);
					auto Range = Tokens[I].Span;
					const bool bPath = Tokens[I++].Is(EDnaTokenKind::Slash);
					while (bPath && I + 1 < Tokens.Num() && Tokens[I].Span.Offset == Range.End())
					{
						Range.Length += Tokens[I++].Span.Length;
					}
					Asset.Length = Range.Length;
					Link(bPath ? TEXT("Asset") : TEXT("Binding"), Input.Slice(Range), {}, Asset);
					for (; I + 2 < Tokens.Num(); ++I)
					{
						if (Tokens[I].IsWord(TEXT("at")) || Tokens[I].IsWord(TEXT("actor")))
						{
							Stage.Roles.Emplace(Tokens[I + 1].Text, At(I + 1));
						}
					}
				}
				else if (Group == TEXT("camera"))
				{
					for (int32 I = 1; I + 2 < Tokens.Num(); ++I)
					{
						if (Tokens[I].Is(EDnaTokenKind::Arrow)) { Cuts.Emplace(Tokens[I + 1].Text, At(I + 1)); }
					}
				}
			}
			for (const auto& Cut : Cuts) { Link(TEXT("Shot"), Cut.Key, Stage.Shots.FindRef(Cut.Key.ToLower()), Cut.Value); }
#else
			Roots.Add(File, FSite{File, 1, 1, 1});
#endif
		}

		void Read(const FString& File, const FString& Body)
		{
			if (File.EndsWith(TEXT(".cases.json")))
			{
				// Keep one copy of the script even when it exercises dozens of weapon kits.
				const auto Suite = MakeShared<FCaseSuite>();
				ReadCaseSites(File, Body, [&](const TCHAR* Kind, const FString& Value, const FSite& Here, const FString& From)
				{
					if (FCString::Strcmp(Kind, TEXT("CaseSet")) == 0)
					{
						const auto Key = InFolder(File, Value + TEXT(".dsks"));
						Suite->Sets.Add(Key, Here);
						Cases.FindOrAdd(Key).Add(Suite);
					}
					else { Suite->Uses.Add(FCaseUse{Kind, Value, Here, From}); }
				});
				return;
			}
			const FString Ext = FPaths::GetExtension(File).ToLower();
			if (Ext == TEXT("dstage") || Ext == TEXT("stage")) { ReadStage(File, Body); return; }
			if (Ext == TEXT("dtr"))
			{
				FRouteSource Parsed;
				TArray<FDiagnostic> Errors;
				if (!ParseRoutes(Body, Parsed.Tree, Errors) || !Tokenize(Body, Parsed.Tokens, Errors)) { return; }
				for (const auto& Token : Parsed.Tokens)
				{
					if (Token.Is(ETokenKind::String))
					{
						Roots.Add(File, Site(File, Token.Span));
						Declare(TEXT("Tree"), Parsed.Tree.Name, Roots.FindChecked(File));
						break;
					}
				}
				Routes.Add(File, MoveTemp(Parsed));
				return;
			}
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
			TMap<int32, FSymbols> TemplateParameters;
			for (int32 I : Header.Children)
			{
				const auto& N = Doc.Nodes[I];
				if (N.Kind == ENodeKind::Template)
				{
					const FWords Args(Doc.Tokens, N.ValueSpan);
					for (int32 K = 1; K < Args.Tokens.Num(); K += 3)
					{
						const auto& Arg = *Args.Tokens[K];
						const auto Position = Site(Doc.FilePath, Arg.Span);
						TemplateParameters.FindOrAdd(I).Add(Arg.Text, Position);
						Declare(TEXT("Argument"), N.Name + TEXT(".") + Arg.Text, Position);
					}
				}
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
				const FSymbols* Arguments = nullptr;
				for (int32 Parent = N.Parent; Parent != INDEX_NONE; Parent = Doc.Nodes[Parent].Parent)
				{
					Arguments = TemplateParameters.Find(Parent);
					if (Arguments) { break; }
				}
				const FWords W(Doc.Tokens, Range);
				for (int32 I = 0; I < W.Tokens.Num(); ++I)
				{
					const auto& Token = *W.Tokens[I];
					if (!Token.Is(ETokenKind::Identifier) || W.At(I - 1, TEXT(".")) || W.At(I - 1, TEXT("@")) || W.At(I + 1, TEXT("="))) { continue; }
					if (!W.At(I + 1, TEXT("(")) && Arguments && Arguments->Contains(Token.Text))
					{
						Link(TEXT("Argument"), Token.Text, Arguments->FindChecked(Token.Text), Site(Doc.FilePath, Token.Span));
						continue;
					}
					const auto* Alias = Source.Imports.Find(Token.Text);
					const bool bQualified = W.At(I + 1, TEXT(".")) && W.Tokens.IsValidIndex(I + 2);
					if (bQualified != (Alias != nullptr)) { continue; }
					const auto* Owner = Alias ? Sources.Find(*Alias) : &Source;
					const int32 Last = I + (bQualified ? 2 : 0);
					const auto& Key = W.Tokens[Last]->Text;
					const FNode* Decl = Owner && Owner->Text.Nodes[Owner->Text.Root].Kind == ENodeKind::Library ? Owner->Member(Key) : nullptr;
					const bool bTemplate = W.At(Last + 1, TEXT("(")) && I == 0 && (N.Kind == ENodeKind::Action ||
						N.Kind == ENodeKind::Hit || N.Kind == ENodeKind::Projectile || N.Kind == ENodeKind::Include);
					if (!bTemplate && W.At(Last + 1, TEXT("("))) { continue; }
					if ((!Decl && !Alias) || (Decl && Decl->Kind != (bTemplate ? ENodeKind::Template : ENodeKind::Constant))) { continue; }
					Link(bTemplate ? TEXT("Template") : TEXT("Constant"), bQualified ? Token.Text + TEXT(".") + Key : Key,
						Decl ? Site(Owner->Text.FilePath, Decl->NameSpan) : FSite(), Site(Doc.FilePath, W.Span(I, Last - I + 1)));
				}
			}
		}

		// The expander keeps whole-node spans. Relocate the selected token to the original member
		// (or template body). Substituted values fall back to their invocation rather than a fabricated offset.
		FSite Map(const FDocument& Doc, const FNode& Node, FSpan Span) const
		{
			if (Node.OriginFile.IsEmpty()) { return Site(Doc.FilePath, Span); }
			const auto* Source = Sources.Find(Node.OriginFile);
			if (!Source) { return Site(Node.OriginFile, Node.OriginSpan); }
			const auto* At = Source->Original(Node.OriginSpan);
			if (!At) { return Site(Node.OriginFile, Node.OriginSpan); }
			if (At->Kind == Node.Kind && At->Name == Node.Name)
			{
				if (Span.Offset == Node.NameSpan.Offset) { return Site(Node.OriginFile, At->NameSpan); }
				if (Span.Offset == Node.ValueSpan.Offset && Span.Length == Node.ValueSpan.Length) { return Site(Node.OriginFile, At->ValueSpan); }
			}
			const FString Spelling = Doc.Slice(Span);
			auto Lookup = [&](const FSource& SourceDoc, const FNode& Original) -> FSite
			{
				const auto& Text = SourceDoc.Text;
				if (Original.Kind == Node.Kind && Text.Slice(Original.HeaderSpan) == Doc.Slice(Node.HeaderSpan))
				{
					Span.Column += Original.HeaderSpan.Column - Node.HeaderSpan.Column;
					Span.Line = Original.HeaderSpan.Line;
					return Site(Text.FilePath, Span);
				}
				const FWords W(Text.Tokens, Original.HeaderSpan);
				for (const auto* Token : W.Tokens)
				{
					const int32 Start = Token->Span.Offset;
					if (Start < Original.ValueSpan.Offset || Start + Span.Length > Original.HeaderSpan.End()) { continue; }
					if (Text.Source.Mid(Start, Span.Length) == Spelling && Token->Span.Length <= Span.Length)
					{
						auto Result = Site(Text.FilePath, Token->Span);
						Result.Length = Span.Length;
						return Result;
					}
				}
				return {};
			};
			auto Result = Lookup(*Source, *At);
			if (!Result.File.IsEmpty()) { return Result; }
			if (const auto* Definition = Sources.Find(Node.DefinitionFile))
			{
				if (const auto* Body = Definition->Original(Node.DefinitionSpan))
				{
					Result = Lookup(*Definition, *Body);
					if (!Result.File.IsEmpty()) { return Result; }
				}
			}
			return Site(Node.OriginFile, At->NameSpan);
		}

		void ReadSet(const FDocument& Doc, FSetScope& Scope)
		{
			Scope.File = Doc.FilePath;
			for (const auto& Node : Doc.Nodes)
			{
				if (Node.Kind != ENodeKind::Field) { continue; }
				const auto& Parent = Doc.Nodes[Node.Parent];
				const auto& Group = Parent.Name;
				const FString Value = Doc.Slice(Node.ValueSpan);
				const FSite Field = Map(Doc, Node, Node.NameSpan);
				if (Parent.Kind == ENodeKind::SkillSet && Node.Name == TEXT("Tree") && Value.Len() > 2)
				{
					Scope.Tree = InFolder(Scope.File, Value.Mid(1, Value.Len() - 2));
					Reach(Scope.Tree, Scope.File);
					Link(TEXT("Tree"), Scope.Tree, Roots.FindRef(Scope.Tree), Map(Doc, Node, Node.ValueSpan), Scope.File);
				}
				else if (Parent.Kind == ENodeKind::Group && Group == TEXT("Skills"))
				{
					const FString File = InFolder(Scope.File, Value + TEXT(".dsk"));
					Declare(TEXT("Slot"), Node.Name, Field);
					Scope.Slots.Add(Node.Name.ToLower(), Field);
					Reach(File, Scope.File);
					Link(TEXT("Skill"), Value, Roots.FindRef(File), Map(Doc, Node, Node.ValueSpan), Scope.File);
					if (const auto* Source = Sources.Find(File)) { Scope.Skills.Add(Node.Name, &Source->Effective()); }
				}
				else if (Parent.Kind == ENodeKind::Group && Group == TEXT("Inputs"))
				{
					const auto Position = Map(Doc, Node, Node.ValueSpan);
					Declare(TEXT("Input"), Value, Position);
					// Multiple physical inputs may share a trigger. Do not pick a declaration arbitrarily.
					const FString Key = Value.ToLower();
					Scope.Inputs.Add(Key, Scope.Inputs.Contains(Key) ? FSite() : Position);
					Link(TEXT("Binding"), Node.Name, {}, Field, Scope.File);
				}
				else if (Parent.Kind == ENodeKind::Group && Group == TEXT("Channels"))
				{
					Scope.Channels.Add(Node.Name.ToLower(), Field);
					Declare(TEXT("Channel"), Node.Name, Field);
				}
				else if (Parent.Kind == ENodeKind::Group && Group == TEXT("Roles"))
				{
					Declare(TEXT("Role"), Node.Name, Field);
					Scope.Roles.Add(Node.Name.ToLower(), Field);
				}
				else if (Node.Name == TEXT("Character") || Node.Name == TEXT("AnimSet") || Node.Name == TEXT("Blueprint") || Node.Name == TEXT("Backend"))
				{
					Link(TEXT("Binding"), Value, {}, Map(Doc, Node, Node.ValueSpan), Scope.File);
				}
			}
		}

		static FString OwnerAction(const FDocument& Doc, const FNode& Node)
		{
			for (int32 I = Node.Parent; I != INDEX_NONE; I = Doc.Nodes[I].Parent)
			{
				if (Doc.Nodes[I].Kind == ENodeKind::Action) { return Doc.Nodes[I].Name; }
			}
			return {};
		}

		void ReadStates(const FDocument& Doc, const FString& Slot, FSetScope& Scope)
		{
			for (const auto& N : Doc.Nodes)
			{
				if (N.Kind == ENodeKind::Action)
				{
					Scope.Actions.Add((Slot + TEXT(".") + N.Name).ToLower(), Map(Doc, N, N.NameSpan));
				}
				else if (N.Kind == ENodeKind::Transition || (N.Kind == ENodeKind::Timed && N.Name == TEXT("window")))
				{
					const bool bEdge = N.Kind == ENodeKind::Transition;
					const FString Label = bEdge ? N.Name : Doc.Slice(N.ValueSpan);
					const FString Path = Slot + TEXT(".") + OwnerAction(Doc, N) + TEXT(".") + Label;
					const auto Position = Map(Doc, N, bEdge ? N.NameSpan : N.ValueSpan);
					Declare(bEdge ? TEXT("Transition") : TEXT("Window"), Path, Position);
					(bEdge ? Scope.Edges : Scope.Windows).Add(Path.ToLower(), Position);
				}
			}
		}

		using FLocate = TFunctionRef<FSite(FSpan)>;

		void State(const FSetScope& Scope, const FString& Name, const FString& LocalSlot, const FWords& W, int32 I, FLocate Locate)
		{
			if (I < 0 || Name.IsEmpty() || Name == TEXT("End") || Name.EndsWith(TEXT(".*"))) { return; }
			FString Slot, Action;
			const bool bQualified = Name.Split(TEXT("."), &Slot, &Action);
			if (bQualified)
			{
				Link(TEXT("Slot"), Slot, Scope.Slots.FindRef(Slot.ToLower()), Locate(W.Span(I)), Scope.File);
			}
			else if (LocalSlot.IsEmpty()) { return; } // Host state on an external route.
			const auto Qualified = bQualified ? Name : LocalSlot + TEXT(".") + Name;
			Link(TEXT("Action"), Qualified, Scope.Actions.FindRef(Qualified.ToLower()), Locate(W.Span(I + (bQualified ? 2 : 0))), Scope.File);
		}

		void Edge(const FSetScope& Scope, const FString& Slot, const FString& From, const FString& Destination,
			const FString& Trigger, const FString& Window, const FString& Fallback, const FWords& W, int32 To, FLocate Locate)
		{
			if (To < 0) { return; }
			State(Scope, Destination, Slot, W, To, Locate);
			const int32 On = W.After(TEXT("on"), To + (Destination.Contains(TEXT(".")) ? 3 : 1));
			if (On < 0) { return; }
			int32 End = On + 1;
			while (W.At(End, TEXT(".")) && W.Tokens.IsValidIndex(End + 1)) { End += 2; }
			if (Trigger.StartsWith(TEXT("Input.")))
			{
				FString Input = Trigger;
				Input.RemoveFromEnd(TEXT(".Released"));
				Link(TEXT("Input"), Trigger, Scope.Inputs.FindRef(Input.ToLower()), Locate(W.Span(On, End - On)), Scope.File);
			}
			if (!Window.IsEmpty() && W.At(End, TEXT("within")))
			{
				const auto Id = From + TEXT(".") + Window;
				Link(TEXT("Window"), Id, Scope.Windows.FindRef(Id.ToLower()), Locate(W.Span(End + 1)), Scope.File);
			}
			if (!Fallback.IsEmpty())
			{
				State(Scope, Fallback, Slot, W, W.Tokens.Num() - (Fallback.Contains(TEXT(".")) ? 3 : 1), Locate);
			}
		}

		void BindRoutes(FSetScope& Scope)
		{
			const auto* Source = Routes.Find(Scope.Tree);
			if (!Source) { return; }
			auto Locate = [&](FSpan Span) { return Site(Scope.Tree, Span); };
			for (const auto& Route : Source->Tree.Routes)
			{
				const FWords W(Source->Tokens, Route.Span);
				const auto Id = Route.From + TEXT(".") + Route.Id;
				if (Route.bOverride)
				{
					Scope.Replaced.Add(Id.ToLower());
					Link(TEXT("OverrideRoute"), Id, Scope.Edges.FindRef(Id.ToLower()), Locate(W.Span(5)), Scope.File);
				}
				else { Declare(TEXT("Route"), Id, Locate(W.Span(0))); }
				State(Scope, Route.From, {}, W, Route.bOverride ? 1 : 2, Locate);
				Edge(Scope, {}, Route.From, Route.Destination, Route.Trigger, Route.Window, Route.Fallback, W,
					W.After(TEXT("->")), Locate);
			}
		}

		void ReadSkill(const FDocument& Doc, const FString& Slot, const FSetScope& Scope)
		{
			FSymbols Hits, Projectiles, Markers, Parameters, LocalRoles;
			TMap<FString, FString> ActionStages;
			for (const auto& N : Doc.Nodes)
			{
				if (N.Kind == ENodeKind::Hit) { Hits.Add(N.Name.ToLower(), Map(Doc, N, N.NameSpan)); }
				if (N.Kind == ENodeKind::Projectile) { Projectiles.Add(N.Name.ToLower(), Map(Doc, N, N.NameSpan)); }
				if (N.Kind == ENodeKind::Parameter)
				{
					const auto Def = Map(Doc, N, N.NameSpan);
					Parameters.Add(N.Name.ToLower(), Def);
					Declare(TEXT("Parameter"), TEXT("Params.") + N.Name, Def);
				}
				if (N.Kind == ENodeKind::Field && Doc.Nodes[N.Parent].Name == TEXT("Roles"))
				{
					const auto Def = Map(Doc, N, N.NameSpan);
					LocalRoles.Add((OwnerAction(Doc, N) + TEXT(".") + N.Name).ToLower(), Def);
					Declare(TEXT("Role"), N.Name, Def);
				}
				if (N.Kind == ENodeKind::Field && N.Name == TEXT("Stage") && Doc.Nodes[N.Parent].Kind == ENodeKind::Action)
				{
					const auto Value = Doc.Slice(N.ValueSpan);
					if (Value.Len() > 2)
					{
						const auto Target = InFolder(Doc.FilePath, Value.Mid(1, Value.Len() - 2));
						Reach(Target, Scope.File);
						ActionStages.Add(OwnerAction(Doc, N), Target);
						Link(TEXT("Stage"), Target, Roots.FindRef(Target), Map(Doc, N, N.ValueSpan), Scope.File);
					}
				}
				if (N.Kind == ENodeKind::Field && Doc.Nodes[N.Parent].Name == TEXT("Markers"))
				{
					const FString Id = OwnerAction(Doc, N) + TEXT(".") + N.Name;
					const auto Def = Map(Doc, N, N.NameSpan);
					Markers.Add(Id.ToLower(), Def);
					Declare(TEXT("Marker"), Id, Def);
				}
			}
			auto Role = [&](const FString& Action, const FString& Name)
			{
				const auto* Position = LocalRoles.Find((Action + TEXT(".") + Name).ToLower());
				return Position ? *Position : Scope.Roles.FindRef(Name.ToLower());
			};
			for (const auto& Pair : ActionStages)
			{
				if (const auto* Stage = Stages.Find(Pair.Value))
				{
					for (const auto& Actor : Stage->Roles)
					{
						Link(TEXT("Role"), Actor.Key, Role(Pair.Key, Actor.Key), Actor.Value, Scope.File);
					}
				}
			}
			for (const auto& N : Doc.Nodes)
			{
				if (N.Parent == INDEX_NONE) { continue; }
				const auto& Parent = Doc.Nodes[N.Parent];
				const FString Action = OwnerAction(Doc, N);
				if (N.Kind == ENodeKind::Field && N.Name == TEXT("Role"))
				{
					const FString Id = Doc.Slice(N.ValueSpan);
					Link(TEXT("Role"), Id, Role(Action, Id), Map(Doc, N, N.ValueSpan), Scope.File);
				}
				if (N.Kind == ENodeKind::Field && N.Name == TEXT("Entry") && Parent.Kind == ENodeKind::Skill)
				{
					const auto Id = Slot + TEXT(".") + Doc.Slice(N.ValueSpan);
					Link(TEXT("Action"), Id, Scope.Actions.FindRef(Id.ToLower()), Map(Doc, N, N.ValueSpan), Scope.File);
				}
				if (N.Kind == ENodeKind::Field && (N.Name == TEXT("Effect") || N.Name == TEXT("Actor") || N.Name == TEXT("Ability")))
				{
					Link(TEXT("Binding"), Doc.Slice(N.ValueSpan), {}, Map(Doc, N, N.ValueSpan), Scope.File);
				}
				if (N.Kind == ENodeKind::Transition)
				{
					const FString From = Slot + TEXT(".") + Action;
					if (!Scope.Replaced.Contains((From + TEXT(".") + N.Name).ToLower()))
					{
						Edge(Scope, Slot, From, N.Destination, N.Trigger, N.Window, N.Fallback, FWords(Doc.Tokens, N.ValueSpan), 0,
							[&](FSpan Span) { return Map(Doc, N, Span); });
					}
				}
				const FWords W(Doc.Tokens, N.HeaderSpan);
				for (int32 I = 0; I < W.Tokens.Num(); ++I)
				{
					if (W.At(I, TEXT("@")) && W.Tokens.IsValidIndex(I + 1))
					{
						const auto Id = Action + TEXT(".") + W.Tokens[I + 1]->Text;
						Link(TEXT("Marker"), Id, Markers.FindRef(Id.ToLower()), Map(Doc, N, W.Span(I + 1)), Scope.File);
					}
					if (W.At(I, TEXT("Params")) && W.At(I + 1, TEXT(".")) && W.Tokens.IsValidIndex(I + 2))
					{
						const auto& Name = W.Tokens[I + 2]->Text;
						Link(TEXT("Parameter"), TEXT("Params.") + Name, Parameters.FindRef(Name.ToLower()), Map(Doc, N, W.Span(I, 3)), Scope.File);
					}
				}
				if (N.Kind != ENodeKind::Timed || !N.ValueSpan.Length) { continue; }
				const FWords Args(Doc.Tokens, N.ValueSpan);
				if (!Args.Tokens.Num()) { continue; }
				const auto& Word = Args.Tokens[0]->Text;
				const auto Position = Map(Doc, N, Args.Span(0));
				if (Parent.Name == TEXT("camera") && Args.At(0, TEXT("->")) && Args.Tokens.Num() > 1)
				{
					const auto* Stage = Stages.Find(ActionStages.FindRef(Action));
					const auto& Shot = Args.Tokens[1]->Text;
					Link(TEXT("Shot"), Shot, Stage ? Stage->Shots.FindRef(Shot.ToLower()) : FSite(), Map(Doc, N, Args.Span(1)), Scope.File);
				}
				else if (Parent.Name == TEXT("hit") && N.Name == TEXT("detect"))
				{
					Link(TEXT("Hit"), Word, Hits.FindRef(Word.ToLower()), Position, Scope.File);
				}
				else if (Parent.Name == TEXT("projectile") && N.Name == TEXT("spawn"))
				{
					Link(TEXT("Projectile"), Word, Projectiles.FindRef(Word.ToLower()), Position, Scope.File);
				}
				else if (Parent.Name == TEXT("anim") || Parent.Name == TEXT("vfx") || Parent.Name == TEXT("audio") || Parent.Name == TEXT("sequence"))
				{
					int32 Begin = Args.At(0, TEXT("Montage")) && Args.At(1, TEXT("(")) && Args.Tokens.IsValidIndex(2) ? 2 : 0;
					int32 End = Begin + 1;
					if (Args.At(Begin, TEXT("/")))
					{
						while (End < Args.Tokens.Num() && Args.Tokens[End - 1]->Span.End() == Args.Tokens[End]->Span.Offset) { ++End; }
					}
					while (Args.At(End, TEXT(".")) && Args.Tokens.IsValidIndex(End + 1)) { End += 2; }
					const auto Span = Args.Span(Begin, End - Begin);
					const FString Raw = Args.Tokens[Begin]->Is(ETokenKind::String) ? Args.Tokens[Begin]->Text : Doc.Slice(Span);
					Link(Raw.StartsWith(TEXT("/")) ? TEXT("Asset") : TEXT("Binding"), Raw, {}, Map(Doc, N, Span), Scope.File);
					const int32 Anchor = Args.After(TEXT("at"), End);
					if (Args.Tokens.IsValidIndex(Anchor))
					{
						const auto& Id = Args.Tokens[Anchor]->Text;
						Link(TEXT("Role"), Id, Role(Action, Id), Map(Doc, N, Args.Span(Anchor)), Scope.File);
					}
					const int32 On = Args.After(TEXT("on"));
					if (Parent.Name == TEXT("anim") && Args.Tokens.IsValidIndex(On))
					{
						const auto& Id = Args.Tokens[On]->Text;
						Link(TEXT("Channel"), Id, Scope.Channels.FindRef(Id.ToLower()), Map(Doc, N, Args.Span(On)), Scope.File);
					}
				}
			}
		}

		void BindCases(const FSetScope& Scope, const FDocument& Doc)
		{
			const auto* Suites = Cases.Find(Scope.File);
			if (!Suites || Scope.File.IsEmpty()) { return; }

			// Retain ambiguity rather than taking whichever edge or alias happened to be visited last.
			FSymbols Aliases, Signals, Edges;
			TSet<FString> Active;
			auto AddUnique = [](FSymbols& Items, const FString& Key, const FSite& Position)
			{
				if (Items.Contains(Key)) { Items[Key] = FSite(); }
				else { Items.Add(Key, Position); }
			};
			for (const auto& N : Doc.Nodes)
			{
				if (N.Kind == ENodeKind::Field && Doc.Nodes[N.Parent].Name == TEXT("Inputs"))
				{
					AddUnique(Aliases, N.Name.ToLower(), Map(Doc, N, N.NameSpan));
				}
			}
			for (const auto& Pair : Scope.Skills)
			{
				const FDocument& Skill = *Pair.Value;
				const bool bPassive = Skill.Nodes.ContainsByPredicate([&](const auto& N)
				{
					return N.Parent == Skill.Root && N.Name == TEXT("Type") && Skill.Slice(N.ValueSpan) == TEXT("Passive");
				});
				if (bPassive) { continue; }
				for (const auto& N : Skill.Nodes)
				{
					if (N.Kind == ENodeKind::Action) { Active.Add(Pair.Key + TEXT(".") + N.Name); }
					if (N.Kind != ENodeKind::Transition) { continue; }
					const FString Id = Pair.Key + TEXT(".") + OwnerAction(Skill, N) + TEXT(".") + N.Name;
					if (Scope.Replaced.Contains(Id.ToLower())) { continue; }
					const auto Position = Map(Skill, N, N.NameSpan);
					AddUnique(Edges, Id, Position);
					if (N.Trigger != TEXT("Completed")) { AddUnique(Signals, N.Trigger.ToLower(), Position); }
				}
			}
			if (const auto* Source = Routes.Find(Scope.Tree))
			{
				for (const auto& Route : Source->Tree.Routes)
				{
					const auto Id = Route.From + TEXT(".") + Route.Id;
					if (Route.bOverride && !Scope.Edges.Contains(Id.ToLower())) { continue; }
					const FWords W(Source->Tokens, Route.Span);
					const auto Position = Site(Scope.Tree, W.Span(Route.bOverride ? 5 : 0));
					AddUnique(Edges, Id, Position);
					if (Route.Trigger != TEXT("Completed")) { AddUnique(Signals, Route.Trigger.ToLower(), Position); }
				}
			}

			auto Resolve = [&](const FCaseUse& Use) -> FSite
			{
				if (Use.Kind == TEXT("CaseCommand"))
				{
					FString Input = Use.Value.ToLower();
					Input.RemoveFromEnd(TEXT(".released"));
					if (const auto* Alias = Aliases.Find(Input)) { return *Alias; }
					if (const auto* Trigger = Scope.Inputs.Find(Input)) { return *Trigger; }
					return Signals.FindRef(Use.Value.ToLower());
				}
				if (Use.Kind == TEXT("CaseState"))
				{
					return Active.Contains(Use.Value) ? Scope.Actions.FindRef(Use.Value.ToLower()) : FSite();
				}
				const bool bAction = Active.Contains(Use.From);
				if (!bAction && Use.From != TEXT("Idle") && Use.From != TEXT("Hit") && Use.From != TEXT("Recover")) { return {}; }
				const auto Suffix = TEXT(".") + Use.Value;
				const auto* Match = Edges.Find(Use.From + Suffix);
				// Group sources are expanded by the linker. Multiple matches are invalid even when IDs agree.
				if (const auto* All = Edges.Find(TEXT("Alive.*") + Suffix))
				{
					if (Match) { return {}; }
					Match = All;
				}
				if (bAction)
				{
					if (const auto* All = Edges.Find(TEXT("Active.*") + Suffix))
					{
						if (Match) { return {}; }
						Match = All;
					}
				}
				return Match ? *Match : FSite();
			};
			for (const auto& Suite : *Suites)
			{
				const auto& Here = Suite->Sets.FindChecked(Scope.File);
				// These are consumers of a loaded set only. Never claim a missing or pending output.
				Impacts.FindOrAdd(Here.File).Add(Scope.File);
				Link(TEXT("CaseSet"), Doc.Nodes[Doc.Root].Name, Roots.FindRef(Scope.File), Here, Scope.File);
				for (const auto& Use : Suite->Uses)
				{
					const auto Target = Resolve(Use);
					if (!Target.File.IsEmpty()) { Link(*Use.Kind, Use.Value, Target, Use.Position, Scope.File); }
				}
			}
		}

		void Bind(const FString& File, const FDocument& Doc)
		{
			FSetScope Scope;
			if (File.EndsWith(TEXT(".dsks"))) { ReadSet(Doc, Scope); }
			else { Scope.Skills.Add(Doc.Nodes[Doc.Root].Name, &Doc); }
			for (const auto& P : Scope.Skills) { ReadStates(*P.Value, P.Key, Scope); }
			BindRoutes(Scope);
			BindCases(Scope, Doc);
			for (const auto& P : Scope.Skills) { ReadSkill(*P.Value, P.Key, Scope); }
		}

		void Index()
		{
			for (auto& Pair : Sources)
			{
				Symbols(Pair.Value);
				if (Pair.Key.EndsWith(TEXT(".dsks"))) { Reach(Pair.Key, Pair.Key); }
				// A plain source has no rewrites. In large folders keep one token/AST copy per such file.
				if (Pair.Key.EndsWith(TEXT(".dskl")) || (Pair.Value.Parent.IsEmpty() && Pair.Value.Imports.IsEmpty())) { continue; }
				TMap<FString, FDocument> Docs;
				Gather(Pair.Key, Docs);
				TArray<FIssue> Issues;
				if (!Expand(Docs, Pair.Key, Pair.Value.Expanded, Issues))
				{
					// Keep direct source navigation usable for syntactically valid drafts.
					Pair.Value.Expanded = FDocument();
				}
			}
			for (const auto& Pair : Sources)
			{
				if (Pair.Key.EndsWith(TEXT(".dsks"))) { Bind(Pair.Key, Pair.Value.Effective()); }
			}
			for (const auto& Pair : Sources)
			{
				if (Pair.Key.EndsWith(TEXT(".dsk")) && !Impacts.Contains(Pair.Key)) { Bind(Pair.Key, Pair.Value.Effective()); }
			}
			for (const auto& Pair : Routes)
			{
				if (!Impacts.Contains(Pair.Key))
				{
					FSetScope Scope;
					Scope.Tree = Pair.Key;
					BindRoutes(Scope);
				}
			}
		}
	};

	static uint64 PositionKey(const FSite& Site)
	{
		return (uint64(Site.Line) << 32) | uint32(Site.Column);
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
		AddCompanions(Files, Builder.Roots);
		auto Less = [](const auto& A, const auto& B)
		{
			if (A.Use.File != B.Use.File) { return A.Use.File < B.Use.File; }
			if (A.Use.Line != B.Use.Line) { return A.Use.Line < B.Use.Line; }
			if (A.Use.Column != B.Use.Column) { return A.Use.Column < B.Use.Column; }
			if (A.Kind != B.Kind) { return A.Kind < B.Kind; }
			if (A.Symbol != B.Symbol) { return A.Symbol < B.Symbol; }
			if (A.Set != B.Set) { return A.Set < B.Set; }
			if (A.Definition.File != B.Definition.File) { return A.Definition.File < B.Definition.File; }
			if (A.Definition.Line != B.Definition.Line) { return A.Definition.Line < B.Definition.Line; }
			if (A.Definition.Column != B.Definition.Column) { return A.Definition.Column < B.Definition.Column; }
			return A.bDefinition < B.bDefinition;
		};
		References.Sort(Less);
		References.SetNum(Algo::Unique(References, [&Less](const auto& A, const auto& B)
		{
			return !Less(A, B) && !Less(B, A);
		}));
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
		// Slot.Action and Skill.Action can refer to the same source; aliases need not match the library ID.
		// Follow exact qualified names, but keep partial text filtering local to the matching rows.
		TMap<FString, TSet<uint64>> Targets;
		const bool bQualified = Query.Contains(TEXT("."));
		if (Line > 0 || bQualified)
		{
			for (const auto& Row : References)
			{
				if (Row.Definition.File.IsEmpty() || (bQualified && !Row.Symbol.Equals(Query, ESearchCase::IgnoreCase))) { continue; }
				if (At(Row.Use) || At(Row.Definition))
				{
					Targets.FindOrAdd(Row.Definition.File).Add(RefIndex::PositionKey(Row.Definition));
				}
			}
		}
		for (const auto& Row : References)
		{
			const auto* Sites = Targets.Find(Row.Definition.File);
			const bool bLinked = Sites && Sites->Contains(RefIndex::PositionKey(Row.Definition));
			if (!bLinked && !At(Row.Use) && !At(Row.Definition)) { continue; }
			if (!(bQualified && bLinked) && !Query.IsEmpty() && !Row.Kind.Contains(Query) && !Row.Symbol.Contains(Query) &&
				!Row.Definition.File.Contains(Query) && !Row.Use.File.Contains(Query) && !Row.Set.Contains(Query)) { continue; }
			Matches.Add(Row);
		}
		return Matches;
	}
}
