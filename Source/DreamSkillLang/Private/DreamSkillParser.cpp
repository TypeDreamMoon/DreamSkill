// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillParser.h"
#include "DreamSkillSyntax.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Lang
{
	namespace Private
	{
		struct FParser : FReader
		{
			using FReader::FReader;

			bool EndLine()
			{
				if (End() || At(TEXT("}"))) return true;
				if (!Peek().Is(ETokenKind::Newline)) return Error(TEXT("DSK2006"), TEXT("Expected the end of the statement."));
				Lines();
				return true;
			}

			int32 Add(int32 Parent, FNode Node)
			{
				Node.Parent = Parent;
				Node.HeaderSpan = ThroughLast(Node.Span);
				Node.Span = Node.HeaderSpan;
				if (Parent != INDEX_NONE)
				{
					Node.Depth = Doc.Nodes[Parent].Depth + 1;
					Doc.Nodes[Parent].Children.Add(Doc.Nodes.Num());
				}
				return Doc.Nodes.Add(MoveTemp(Node));
			}

			bool Call(FNode& Node)
			{
				const FSpan Start = Peek().Span;
				if (!Reference(Node.Name)) return false;
				Node.NameSpan = ThroughLast(Start);
				if (!Expect(TEXT("(")) || !Elements(TEXT(")"), true, 0)) return false;
				Node.ValueSpan = ThroughLast(Start);
				return true;
			}

			bool Transition(FNode& Node)
			{
				Node.Kind = ENodeKind::Transition;
				if (Node.bOverride)
				{
					while (Accept(TEXT(".")))
					{
						FString Segment;
						if (!Identifier(Segment)) return false;
						Node.Name += TEXT(".") + Segment;
					}
					Node.NameSpan = ThroughLast(Node.NameSpan);
				}
				if (!Expect(TEXT("->"))) return false;
				const FSpan Start = Peek().Span;
				if (!Reference(Node.Destination)) return false;
				if (!AcceptWord(TEXT("on"))) return Error(TEXT("DSK2011"), TEXT("Expected 'on' and a transition trigger."));
				if (!Reference(Node.Trigger)) return false;
				if (AcceptWord(TEXT("within")) && !Identifier(Node.Window)) return false;
				if (AcceptWord(TEXT("when")))
				{
					const FSpan Guard = Peek().Span;
					if (!Expression()) return false;
					Node.GuardSpan = ThroughLast(Guard);
				}
				if (AcceptWord(TEXT("priority")) && !Identifier(Node.Priority)) return false;
				if (AcceptWord(TEXT("else")) && !Reference(Node.Fallback)) return false;
				Node.ValueSpan = ThroughLast(Start);
				return true;
			}

			bool Timeline(int32 Parent)
			{
				int32 Track = INDEX_NONE;
				int32 Indent = 0;
				while (!End() && !At(TEXT("}")))
				{
					FNode Node;
					Node.Span = Peek().Span;
					if (Peek().Is(ETokenKind::Identifier))
					{
						if (Track != INDEX_NONE && Doc.Nodes[Track].Children.IsEmpty())
						{
							return Error(TEXT("DSK2012"), TEXT("Expected an indented timed statement."), Doc.Nodes[Track].Span);
						}
						Node.Keyword = Peek().Text;
						if (AcceptWord(TEXT("include")))
						{
							Node.Kind = ENodeKind::Include;
							if (!Call(Node)) return false;
							Add(Parent, MoveTemp(Node));
							Track = INDEX_NONE;
						}
						else
						{
							Node.Kind = ENodeKind::Track;
							if (!Identifier(Node.Name, &Node.NameSpan)) return false;
							Track = Add(Parent, MoveTemp(Node));
							Indent = 0;
						}
					}
					else
					{
						if (Track == INDEX_NONE) return Error(TEXT("DSK2013"), TEXT("Expected a track name before its timed statements."));
						if (Node.Span.Column <= Doc.Nodes[Track].HeaderSpan.Column || (Indent && Node.Span.Column != Indent))
						{
							return Error(TEXT("DSK2014"), TEXT("Timed statements must be indented consistently under their track."));
						}
						Indent = Node.Span.Column;
						Node.Kind = ENodeKind::Timed;
						if (!Time(Node.StartTime)) return false;
						if (Accept(TEXT("..")) && !Time(Node.EndTime)) return false;
						if (!Identifier(Node.Name, &Node.NameSpan)) return false;
						Node.Keyword = Node.Name;
						const FSpan Args = Peek().Span;
						// DreamStage names a shot after an arrow. Keep the arrow in the original argument span.
						if (Doc.Nodes[Track].Name == TEXT("camera") &&
							(Node.Name == TEXT("cut") || Node.Name == TEXT("whip") || Node.Name == TEXT("blend")) &&
							Accept(TEXT("->")))
						{
							FString Shot;
							if (!Identifier(Shot)) return false;
						}
						while (!End() && !At(TEXT("}")) && !Peek().Is(ETokenKind::Newline))
						{
							if (!Expression()) return false;
						}
						if (Args.Offset < Doc.Tokens[Previous].Span.End()) Node.ValueSpan = ThroughLast(Args);
						Add(Track, MoveTemp(Node));
						Doc.Nodes[Track].Span = ThroughLast(Doc.Nodes[Track].Span);
					}
					if (!EndLine()) return false;
				}
				if (Track != INDEX_NONE && Doc.Nodes[Track].Children.IsEmpty())
				{
					return Error(TEXT("DSK2012"), TEXT("Expected an indented timed statement."), Doc.Nodes[Track].Span);
				}
				return true;
			}

			bool Template(FNode& Node)
			{
				Node.Kind = ENodeKind::Template;
				if (!Word(TEXT("Hit")) && !Word(TEXT("Tracks")) && !Word(TEXT("Action")))
				{
					return Error(TEXT("DSK2015"), TEXT("A template must define Hit, Tracks or Action."));
				}
				Node.Type = Take().Text;
				if (!Identifier(Node.Name, &Node.NameSpan) || !Expect(TEXT("("))) return false;
				if (Accept(TEXT(")"))) return true;
				const FSpan Start = Peek().Span;
				TSet<FString> Parameters;
				do
				{
					FString Type, Name;
					if (!Identifier(Type) || !Identifier(Name)) return false;
					if (Parameters.Contains(Name)) return Error(TEXT("DSK2004"), TEXT("Duplicate template parameter."), Doc.Tokens[Previous].Span);
					Parameters.Add(Name);
				} while (Accept(TEXT(",")));
				Node.ValueSpan = ThroughLast(Start);
				return Expect(TEXT(")"));
			}

			bool Assignment(FNode& Node, bool bDefinition)
			{
				if (!Expect(TEXT("="))) return false;
				const FSpan Start = Peek().Span;
				if (bDefinition)
				{
					FNode Invocation;
					if (!Call(Invocation)) return false;
				}
				else if (!Expression()) return false;
				Node.ValueSpan = ThroughLast(Start);
				return true;
			}

			bool Statement(int32 Parent, FNode& Node, bool& bBlock)
			{
				const FNode& Owner = Doc.Nodes[Parent];
				Node.Span = Peek().Span;
				if (Owner.Kind == ENodeKind::Handler || Owner.Keyword == TEXT("Execute"))
				{
					Node.Kind = ENodeKind::Call;
					Node.Keyword = Peek().Text;
					return Call(Node);
				}

				Node.bOverride = AcceptWord(TEXT("Override"));
				if (!Identifier(Node.Name, &Node.NameSpan)) return false;
				Node.Keyword = Node.Name;
				if (Owner.Keyword == TEXT("Transitions")) return Transition(Node);
				if (Owner.Kind == ENodeKind::Library)
				{
					if (Node.Keyword.Equals(TEXT("Template"), ESearchCase::CaseSensitive))
					{
						bBlock = true;
						return Template(Node);
					}
					if (!Node.Keyword.Equals(TEXT("Const"), ESearchCase::CaseSensitive))
					{
						return Error(TEXT("DSK2016"), TEXT("Expected Const or Template in a library."), Node.NameSpan);
					}
					Node.Kind = ENodeKind::Constant;
					return Identifier(Node.Type) && Identifier(Node.Name, &Node.NameSpan) && Assignment(Node, false);
				}
				if (Owner.Keyword == TEXT("Params"))
				{
					Node.Kind = ENodeKind::Parameter;
					Node.Type = Node.Keyword;
					return Identifier(Node.Name, &Node.NameSpan) && Assignment(Node, false);
				}
				if (At(TEXT("=")))
				{
					Node.Kind = ENodeKind::Field;
					return Assignment(Node, false);
				}
				const FString& Key = Node.Keyword;
				bBlock = true;
				if (Key.Equals(TEXT("Action"), ESearchCase::CaseSensitive) || Key.Equals(TEXT("Hit"), ESearchCase::CaseSensitive)
					|| Key.Equals(TEXT("Projectile"), ESearchCase::CaseSensitive))
				{
					Node.Kind = Key == TEXT("Action") ? ENodeKind::Action : Key == TEXT("Hit") ? ENodeKind::Hit : ENodeKind::Projectile;
					if (!Identifier(Node.Name, &Node.NameSpan)) return false;
					bBlock = !At(TEXT("="));
					return bBlock || Assignment(Node, true);
				}
				if (Key.Equals(TEXT("OnHit"), ESearchCase::CaseSensitive) || Key.Equals(TEXT("OnGrant"), ESearchCase::CaseSensitive))
				{
					Node.Kind = ENodeKind::Handler;
					if (!Identifier(Node.Name, &Node.NameSpan)) return false;
					if (!AcceptWord(TEXT("once")) || (!Word(TEXT("PerAction")) && !Word(TEXT("PerTarget"))))
					{
						return Error(TEXT("DSK2017"), TEXT("Expected 'once PerAction' or 'once PerTarget'."));
					}
					Node.Type = Take().Text;
					return true;
				}
				Node.Kind = Key.Equals(TEXT("Timeline"), ESearchCase::CaseSensitive) ? ENodeKind::Timeline : ENodeKind::Group;
				return true;
			}

			bool Block(int32 Parent)
			{
				if (Doc.Nodes[Parent].Depth > 96) return Error(TEXT("DSK2005"), TEXT("Block nesting exceeds 96 levels."));
				Lines();
				if (!Expect(TEXT("{"))) return false;
				Lines();
				const ENodeKind Kind = Doc.Nodes[Parent].Kind;
				if (Kind == ENodeKind::Timeline || (Kind == ENodeKind::Template && Doc.Nodes[Parent].Type == TEXT("Tracks")))
				{
					if (!Timeline(Parent)) return false;
				}
				else
				{
					TSet<FString> Names;
					while (!End() && !At(TEXT("}")))
					{
						FNode Node;
						bool bBlock = false;
						if (!Statement(Parent, Node, bBlock)) return false;
						if (Node.Kind != ENodeKind::Call && Node.Kind != ENodeKind::Handler)
						{
							const FString Id = FString::FromInt(static_cast<int32>(Node.Kind)) + TEXT(":") + Node.Name;
							if (Names.Contains(Id)) return Error(TEXT("DSK2004"), FString::Printf(TEXT("Duplicate declaration '%s'."), *Node.Name), Node.NameSpan);
							Names.Add(Id);
						}
						const int32 Index = Add(Parent, MoveTemp(Node));
						if (bBlock && !Block(Index)) return false;
						if (!EndLine()) return false;
					}
				}
				if (!Expect(TEXT("}"))) return false;
				Doc.Nodes[Parent].Span = ThroughLast(Doc.Nodes[Parent].Span);
				return true;
			}

			bool File()
			{
				Lines();
				TSet<FString> Aliases;
				while (Word(TEXT("use")))
				{
					FNode Node;
					Node.Kind = ENodeKind::Import;
					Node.Keyword = Peek().Text;
					Node.Span = Take().Span;
					if (!Peek().Is(ETokenKind::String)) return Error(TEXT("DSK2018"), TEXT("Expected a quoted library path."));
					Node.ValueSpan = Peek().Span;
					Node.ImportPath = Take().Text;
					if (!AcceptWord(TEXT("as"))) return Error(TEXT("DSK2018"), TEXT("Expected 'as' followed by a library alias."));
					if (!Identifier(Node.Name, &Node.NameSpan)) return false;
					if (Aliases.Contains(Node.Name)) return Error(TEXT("DSK2004"), TEXT("Duplicate library alias."), Node.NameSpan);
					Aliases.Add(Node.Name);
					Doc.Imports.Add(Add(INDEX_NONE, MoveTemp(Node)));
					if (!EndLine()) return false;
				}

				FNode Root;
				if (Word(TEXT("Skill"))) Root.Kind = ENodeKind::Skill;
				else if (Word(TEXT("SkillSet"))) Root.Kind = ENodeKind::SkillSet;
				else if (Word(TEXT("Library"))) Root.Kind = ENodeKind::Library;
				else return Error(TEXT("DSK2007"), TEXT("Expected Skill, SkillSet or Library."));

				const FString Extension = FPaths::GetExtension(Doc.FilePath).ToLower();
				if ((Extension == TEXT("dsk") && Root.Kind != ENodeKind::Skill)
					|| (Extension == TEXT("dsks") && Root.Kind != ENodeKind::SkillSet)
					|| (Extension == TEXT("dskl") && Root.Kind != ENodeKind::Library))
				{
					return Error(TEXT("DSK2008"), TEXT("The document header does not match its file extension."));
				}
				Root.Span = Peek().Span;
				Root.Keyword = Take().Text;
				if (!Identifier(Root.Name, &Root.NameSpan)) return false;
				if (Root.Kind != ENodeKind::Library && Accept(TEXT(":")) && !Reference(Root.Base)) return false;
				Doc.Root = Add(INDEX_NONE, MoveTemp(Root));
				if (!Block(Doc.Root)) return false;
				Lines();
				return End() || Error(TEXT("DSK2009"), TEXT("Only one top-level document is allowed per file."));
			}
		};
	}

	bool Parse(const FString& Source, FDocument& Out, TArray<FDiagnostic>& OutDiagnostics, const FString& FilePath)
	{
		// Make a fresh document so Parse(Out.Source, Out, ..., Out.FilePath) is safe.
		FDocument Fresh;
		Fresh.Source = Source;
		Fresh.FilePath = FilePath;
		Out = MoveTemp(Fresh);
		if (!Tokenize(Out.Source, Out.Tokens, OutDiagnostics)) return false;
		return Private::FParser(Out, OutDiagnostics).File();
	}

	bool ParseTime(const FString& Text, FSpan& Out, TArray<FDiagnostic>& OutDiagnostics)
	{
		Out = {};
		FDocument Doc;
		if (!Tokenize(Text, Doc.Tokens, OutDiagnostics)) return false;
		Private::FReader Reader(Doc, OutDiagnostics);
		for (const FToken& Token : Doc.Tokens)
		{
			if (Token.Is(ETokenKind::Comment) || Token.Is(ETokenKind::Newline) || Token.Is(ETokenKind::Bom))
			{
				return Reader.Error(TEXT("DSK2010"), TEXT("Expected one time expression."), Token.Span);
			}
		}
		FSpan Span;
		if (!Reader.Time(Span)) return false;
		if (!Reader.End()) return Reader.Error(TEXT("DSK2010"), TEXT("Unexpected text after the time expression."));
		Out = Span;
		return true;
	}
}
