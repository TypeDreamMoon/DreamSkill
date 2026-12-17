// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillRoutes.h"
#include "DreamSkillSyntax.h"

namespace UE::DreamSkill::Lang
{
	namespace Private
	{
		struct FRouteReader : FReader
		{
			using FReader::FReader;

			bool Header(FString& Name)
			{
				if (!AcceptWord(TEXT("StateTree")))
				{
					return Error(TEXT("DSK2050"), TEXT("Expected StateTree(Name=\"...\", Schema=SkillComponent)."));
				}
				if (!Expect(TEXT("("))) return false;
				bool bSchema = false;
				do
				{
					Lines();
					if (Word(TEXT("Name")) && Name.IsEmpty())
					{
						Take();
						if (!Expect(TEXT("="))) return false;
						if (!Peek().Is(ETokenKind::String) || Peek().Text.TrimStartAndEnd().IsEmpty())
						{
							return Error(TEXT("DSK2050"), TEXT("Expected a non-empty quoted tree name."));
						}
						Name = Take().Text;
					}
					else if (Word(TEXT("Schema")) && !bSchema)
					{
						Take();
						if (!Expect(TEXT("="))) return false;
						if (!AcceptWord(TEXT("SkillComponent")))
						{
							return Error(TEXT("DSK2050"), TEXT("SkillRoutes requires Schema=SkillComponent."));
						}
						bSchema = true;
					}
					else
					{
						return Error(TEXT("DSK2050"), TEXT("Expected Name and Schema exactly once in the tree header."));
					}
					Lines();
				} while (Accept(TEXT(",")));
				if (!bSchema || Name.IsEmpty())
				{
					return Error(TEXT("DSK2050"), TEXT("Missing tree Name or Schema=SkillComponent."));
				}
				return Expect(TEXT(")"));
			}

			/** A host state or Slot.Action. Only a source may name a state group. */
			bool State(FString& Out, bool bSource = false)
			{
				if (!Identifier(Out)) return false;
				if (Accept(TEXT(".")))
				{
					if (bSource && At(TEXT("*")))
					{
						if (!Out.Equals(TEXT("Alive"), ESearchCase::CaseSensitive) && !Out.Equals(TEXT("Active"), ESearchCase::CaseSensitive))
						{
							return Error(TEXT("DSK2051"), TEXT("Only Alive.* and Active.* are supported source groups."));
						}
						Take();
						Out += TEXT(".*");
					}
					else
					{
						FString Action;
						if (!Identifier(Action)) return false;
						Out += TEXT(".") + Action;
					}
				}
				return true;
			}

			bool Route(FRoute& Edge)
			{
				const FSpan Start = Peek().Span;
				Edge.bOverride = AcceptWord(TEXT("Override"));
				if (Edge.bOverride)
				{
					FString Slot, Action;
					if (!Identifier(Slot) || !Expect(TEXT(".")) || !Identifier(Action)
						|| !Expect(TEXT(".")) || !Identifier(Edge.Id)) return false;
					Edge.From = Slot + TEXT(".") + Action;
				}
				else
				{
					if (!Identifier(Edge.Id)) return false;
					if (!AcceptWord(TEXT("from"))) return Error(TEXT("DSK2051"), TEXT("Expected 'from' after the route ID."));
					if (!State(Edge.From, true)) return false;
				}

				if (!Expect(TEXT("->")) || !State(Edge.Destination)) return false;
				if (!AcceptWord(TEXT("on"))) return Error(TEXT("DSK2051"), TEXT("Expected 'on' followed by a trigger."));
				if (!Reference(Edge.Trigger)) return false;
				if (AcceptWord(TEXT("within")) && !Identifier(Edge.Window)) return false;
				if (AcceptWord(TEXT("when")))
				{
					const FSpan Guard = Peek().Span;
					if (!Expression()) return false;
					Edge.Guard = Doc.Slice(ThroughLast(Guard));
				}
				if (AcceptWord(TEXT("priority")))
				{
					if (!Word(TEXT("Low")) && !Word(TEXT("Normal")) && !Word(TEXT("Medium")) && !Word(TEXT("High")) && !Word(TEXT("Critical")))
					{
						return Error(TEXT("DSK2051"), TEXT("Expected Low, Normal, Medium, High or Critical priority."));
					}
					Edge.Priority = Take().Text;
				}
				if (AcceptWord(TEXT("else")) && !State(Edge.Fallback)) return false;
				if (!Peek().Is(ETokenKind::Newline) && !At(TEXT("}")))
				{
					return Error(TEXT("DSK2051"), TEXT("Expected the end of the route. Use within, when, priority and else in that order."));
				}
				Edge.Span = ThroughLast(Start);
				return true;
			}

			bool ReadRoutes(FRouteDocument& Out)
			{
				Lines();
				if (!Header(Out.Name)) return false;
				Lines();
				if (!Expect(TEXT("{"))) return false;
				Lines();
				if (!AcceptWord(TEXT("SkillRoutes"))) return Error(TEXT("DSK2050"), TEXT("Expected a SkillRoutes block."));
				Lines();
				if (!Expect(TEXT("{"))) return false;
				Lines();

				TMap<FString, FSpan> Seen;
				while (!At(TEXT("}")) && !End())
				{
					FRoute Edge;
					if (!Route(Edge)) return false;
					const FString Key = Edge.From + TEXT(".") + Edge.Id;
					const FString Folded = Key.ToLower();
					if (const FSpan* First = Seen.Find(Folded))
					{
						return Error(TEXT("DSK1101"), FString::Printf(TEXT("Duplicate route '%s'. First declared at %d:%d."),
							*Key, First->Line, First->Column), Edge.Span);
					}
					Seen.Add(Folded, Edge.Span);
					Out.Routes.Add(MoveTemp(Edge));
					Lines();
				}
				if (!Expect(TEXT("}"))) return false;
				Lines();
				if (!Expect(TEXT("}"))) return false;
				Lines();
				return End() || Error(TEXT("DSK2050"), TEXT("Expected only one route document."));
			}
		};
	}

	bool ParseRoutes(const FString& Source, FRouteDocument& Out, TArray<FDiagnostic>& Diagnostics)
	{
		Out = {};
		FDocument Document;
		if (!Tokenize(Source, Document.Tokens, Diagnostics)) return false;
		Document.Source = Source;
		FRouteDocument Parsed;
		if (!Private::FRouteReader(Document, Diagnostics).ReadRoutes(Parsed)) return false;
		Out = MoveTemp(Parsed);
		return true;
	}
}
