// Copyright DreamMoon. All Rights Reserved.

#include "DskRouteLink.h"

namespace UE::DreamSkill::Compiler
{
	namespace RouteLink
	{
		struct FState
		{
			FName Slot;
			const FDreamSkillAction* Action = nullptr;
		};

		struct FCandidate
		{
			FDreamSkillRoute Route;
			Lang::FSpan Span;
			bool bExternal = false;
		};

		static bool Priority(const FString& Text, EDreamSkillPriority& Out)
		{
			if (Text.IsEmpty() || Text == TEXT("Normal")) Out = EDreamSkillPriority::Normal;
			else if (Text == TEXT("Low")) Out = EDreamSkillPriority::Low;
			else if (Text == TEXT("Medium")) Out = EDreamSkillPriority::Medium;
			else if (Text == TEXT("High")) Out = EDreamSkillPriority::High;
			else if (Text == TEXT("Critical")) Out = EDreamSkillPriority::Critical;
			else return false;
			return true;
		}

		// Only prove direct logical complements, never infer exclusion from two unrelated tests.
		// In particular, "!A || B" does not negate "A || B".
		static bool Negates(const FString& Negative, const FString& Positive)
		{
			if (Positive.IsEmpty() || !Negative.StartsWith(TEXT("!"))) return false;
			const FString Operand = Negative.Mid(1).TrimStart();
			if (!Operand.Equals(Positive, ESearchCase::CaseSensitive)
				&& !Operand.Equals(TEXT("(") + Positive + TEXT(")"), ESearchCase::CaseSensitive)) return false;

			TArray<Lang::FToken> Tokens;
			TArray<Lang::FDiagnostic> Diagnostics;
			if (!Lang::Tokenize(Operand, Tokens, Diagnostics)) return false;
			int32 Depth = 0;
			for (const Lang::FToken& Token : Tokens)
			{
				if (!Token.Is(Lang::ETokenKind::Symbol)) continue;
				if (Token.Text == TEXT("(") || Token.Text == TEXT("[")) ++Depth;
				else if (Token.Text == TEXT(")") || Token.Text == TEXT("]")) --Depth;
				else if (Depth == 0 && Token.Text != TEXT(".") && Token.Text != TEXT("!")) return false;
			}
			return Depth == 0;
		}

		struct FLinker
		{
			const Lang::FDocument& Set;
			const FString& RouteFile;
			TArray<FIssue>& Issues;
			TMap<FName, FState> States;
			TArray<FName> Alive;
			TArray<FName> Active;
			TArray<FCandidate> Candidates;
			TMap<FName, TMap<FName, int32>> BySource;

			FLinker(const Lang::FDocument& InSet, const FString& InFile, TArray<FIssue>& InIssues)
				: Set(InSet), RouteFile(InFile), Issues(InIssues) {}

			bool Report(const FString& File, Lang::FSpan Span, const TCHAR* Code, const FString& Message)
			{
				Issues.Add(FIssue{File, Lang::FDiagnostic{Code, Message, Span}});
				return false;
			}

			bool Fail(const FCandidate& Item, const TCHAR* Code, const FString& Reason, const FCandidate* Other = nullptr)
			{
				const FDreamSkillTransition& Edge = Item.Route.Edge;
				FString Message = FString::Printf(TEXT("%s.%s: %s"), *Item.Route.From.ToString(), *Edge.Id.ToString(), *Reason);
				if (Other)
				{
					Message += FString::Printf(TEXT(" See '%s' at %s(%d,%d)."), *Other->Route.Edge.Id.ToString(),
						*Other->Route.Edge.SourceFile, Other->Span.Line, Other->Span.Column);
				}
				return Report(Edge.SourceFile, Item.Span, Code, Message);
			}

			bool Merge(FCandidate Item)
			{
				const FName Id = Item.Route.Edge.Id;
				TMap<FName, int32>& Edges = BySource.FindOrAdd(Item.Route.From);
				if (const int32* Index = Edges.Find(Id))
				{
					FCandidate& Original = Candidates[*Index];
					if (!Item.Route.bOverride || Original.bExternal)
					{
						return Fail(Item, TEXT("DSK2102"), TEXT("Duplicate route. Only an internal route can be overridden once."), &Original);
					}
					Original = MoveTemp(Item);
					return true;
				}
				if (Item.Route.bOverride)
				{
					return Fail(Item, TEXT("DSK2102"), TEXT("Override does not name an internal route."));
				}
				Edges.Add(Id, Candidates.Add(MoveTemp(Item)));
				return true;
			}

			bool Internal(const TMap<FName, FDreamSkillDefinition>& Slots)
			{
				Alive = {TEXT("Idle"), TEXT("Hit"), TEXT("Recover")};
				for (FName Host : Alive) States.Add(Host);
				States.Add(TEXT("Dead"));

				TArray<FName> Keys;
				Slots.GetKeys(Keys);
				Keys.Sort(FNameLexicalLess());
				for (FName Slot : Keys)
				{
					const FDreamSkillDefinition& Skill = Slots.FindChecked(Slot);
					for (const FDreamSkillAction& Action : Skill.Actions)
					{
						const FString Path = Slot.ToString() + TEXT(".") + Action.Id.ToString();
						if (Path.Len() >= NAME_SIZE)
						{
							return Report(Set.FilePath, {}, TEXT("DSK2101"), TEXT("Action path exceeds the engine name limit."));
						}
						const FName From(*Path);
						States.Add(From, FState{Slot, &Action});
						if (!Skill.bPassive)
						{
							Alive.Add(From);
							Active.Add(From);
						}
						for (const FDreamSkillTransition& Edge : Action.Transitions)
						{
							FCandidate Item;
							Item.Route.From = From;
							Item.Route.Edge = Edge;
							if (Item.Route.Edge.SourceFile.IsEmpty()) Item.Route.Edge.SourceFile = Set.FilePath;
							Item.Span.Line = FMath::Max(1, Edge.SourceLine);
							if (!Merge(MoveTemp(Item))) return false;
						}
					}
				}
				return true;
			}

			bool External(const Lang::FRoute& Input)
			{
				if (Input.Id.Len() >= NAME_SIZE || Input.From.Len() >= NAME_SIZE || Input.Trigger.Len() >= NAME_SIZE
					|| Input.Window.Len() >= NAME_SIZE || Input.Destination.Len() >= NAME_SIZE || Input.Fallback.Len() >= NAME_SIZE)
				{
					return Report(RouteFile, Input.Span, TEXT("DSK2101"), TEXT("Route reference exceeds the engine name limit."));
				}
				FCandidate Item;
				Item.Span = Input.Span;
				Item.bExternal = true;
				Item.Route.From = FName(*Input.From);
				Item.Route.bOverride = Input.bOverride;
				FDreamSkillTransition& Edge = Item.Route.Edge;
				Edge.Id = FName(*Input.Id);
				Edge.Target = FName(*Input.Destination);
				Edge.Trigger = FName(*Input.Trigger);
				Edge.Window = FName(*Input.Window);
				Edge.Fallback = FName(*Input.Fallback);
				Edge.Guard = Input.Guard;
				Edge.SourceFile = RouteFile;
				Edge.SourceLine = Input.Span.Line;
				if (!Priority(Input.Priority, Edge.Priority))
				{
					return Fail(Item, TEXT("DSK2101"), TEXT("Unknown route priority."));
				}
				if ((!Input.Window.IsEmpty() && Edge.Window.IsNone()) || (!Input.Fallback.IsEmpty() && Edge.Fallback.IsNone()))
				{
					return Fail(Item, TEXT("DSK2101"), TEXT("Expected a window or fallback other than None."));
				}
				const TArray<FName>* Group = Input.From == TEXT("Alive.*") ? &Alive : Input.From == TEXT("Active.*") ? &Active : nullptr;
				if (!Group) return Merge(MoveTemp(Item));
				for (FName From : *Group)
				{
					Item.Route.From = From;
					if (!Merge(Item)) return false;
				}
				return true;
			}

			bool Resolve(const FCandidate& Item, const FState& Source, FName& Name, const TCHAR* Role)
			{
				if (Name == TEXT("End")) return true;
				FString Path = Name.ToString();
				if (!Item.bExternal && !Path.Contains(TEXT(".")))
				{
					Path = Source.Slot.ToString() + TEXT(".") + Path;
				}
				if (Path.Len() >= NAME_SIZE || !States.Contains(FName(*Path)))
				{
					return Fail(Item, TEXT("DSK2101"), FString::Printf(TEXT("Unknown %s '%s'."), Role, *Path));
				}
				Name = FName(*Path);
				return true;
			}

			// Check the final set only. A replaced edge cannot produce a spurious conflict.
			bool Validate()
			{
				for (int32 I = 0; I < Candidates.Num(); ++I)
				{
					FCandidate& Item = Candidates[I];
					const FName From = Item.Route.From;
					const FState* State = States.Find(From);
					if (!State || From == TEXT("Dead"))
					{
						return Fail(Item, TEXT("DSK2101"), TEXT("Expected an action or a non-terminal host state as the source."));
					}
					FDreamSkillTransition& Edge = Item.Route.Edge;
					if (Edge.Id.IsNone() || Edge.Trigger.IsNone() || Edge.Target.IsNone())
					{
						return Fail(Item, TEXT("DSK2101"), TEXT("Expected a route ID, trigger and target."));
					}
					if (!Resolve(Item, *State, Edge.Target, TEXT("target"))) return false;
					if (!Edge.Fallback.IsNone() && !Resolve(Item, *State, Edge.Fallback, TEXT("fallback"))) return false;
					const FDreamSkillAction* Action = State->Action;
					if (Action && Action->bInstant && (Edge.Trigger != TEXT("Completed") || Edge.Target != TEXT("End") || !Edge.Fallback.IsNone()))
					{
						return Fail(Item, TEXT("DSK2101"), TEXT("Instant actions can only complete directly to End."));
					}
					const FDreamSkillWindow* Window = Action ? Action->FindWindow(Edge.Window) : nullptr;
					if (!Edge.Window.IsNone() && !Window)
					{
						return Fail(Item, TEXT("DSK2101"), FString::Printf(TEXT("Unknown window '%s' on '%s'."), *Edge.Window.ToString(), *From.ToString()));
					}

					for (const auto& Pair : BySource.FindChecked(From))
					{
						if (Pair.Value >= I) continue;
						const FCandidate& Earlier = Candidates[Pair.Value];
						const FDreamSkillTransition& Other = Earlier.Route.Edge;
						if (Edge.Trigger != Other.Trigger || Edge.Priority != Other.Priority) continue;
						const FDreamSkillWindow* Previous = Action ? Action->FindWindow(Other.Window) : nullptr;
						if (Window && Previous && (Window->EndMs <= Previous->StartMs || Previous->EndMs <= Window->StartMs)) continue;
						if (Negates(Edge.Guard, Other.Guard) || Negates(Other.Guard, Edge.Guard)) continue;
						const FString Reason = FString::Printf(TEXT("Overlapping routes for '%s' at the same priority."), *Edge.Trigger.ToString());
						// If a replacement occupied an earlier internal slot, point back to the override first.
						if (Earlier.bExternal && !Item.bExternal) return Fail(Earlier, TEXT("DSK2102"), Reason, &Item);
						return Fail(Item, TEXT("DSK2102"), Reason, &Earlier);
					}
				}
				return true;
			}
		};
	}

	bool LinkRoutes(const Lang::FDocument& SetDoc, const FString& RouteFile, const Lang::FRouteDocument& External,
		const TMap<FName, FDreamSkillDefinition>& Slots, TArray<FDreamSkillRoute>& Out, TArray<FIssue>& Issues)
	{
		RouteLink::FLinker Linker(SetDoc, RouteFile, Issues);
		if (!Linker.Internal(Slots)) return false;
		for (const Lang::FRoute& Edge : External.Routes)
		{
			if (!Linker.External(Edge)) return false;
		}
		if (!Linker.Validate()) return false;
		Out.Reset(Linker.Candidates.Num());
		for (RouteLink::FCandidate& Item : Linker.Candidates)
		{
			Out.Add(MoveTemp(Item.Route));
		}
		return true;
	}
}
