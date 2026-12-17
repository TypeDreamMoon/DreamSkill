// Copyright DreamMoon. All Rights Reserved.

#include "DskLower.h"

#include "DskLowerPrivate.h"

namespace UE::DreamSkill::Compiler::Lowering
{
	static bool CheckNames(const FDocument& Doc, TArray<FIssue>& Issues)
	{
		// Check the limits before constructing any FNames. Handlers can differ by their once scope.
		for (const FNode& Node : Doc.Nodes)
		{
			if (Node.Name.Len() >= NAME_SIZE || Node.Type.Len() >= NAME_SIZE || Node.Destination.Len() >= NAME_SIZE
				|| Node.Trigger.Len() >= NAME_SIZE || Node.Window.Len() >= NAME_SIZE || Node.Fallback.Len() >= NAME_SIZE
				|| Node.Name == TEXT("None") || Node.Window == TEXT("None") || Node.Fallback == TEXT("None"))
			{
				return Fail(Issues, Doc, Node, TEXT("DSK1101"), TEXT("Name is too long or reserved."));
			}
			TSet<FString> Seen;
			for (int32 Index : Node.Children)
			{
				const FNode& Child = Doc.Nodes[Index];
				if (Child.Kind == ENodeKind::Call || Child.Kind == ENodeKind::Track || Child.Kind == ENodeKind::Timed) { continue; }
				const FString Id = Child.Kind == ENodeKind::Handler
					? Child.Keyword + TEXT(".") + Child.Name + TEXT(".") + Child.Type : Child.Name;
				if (Seen.Contains(Id))
				{
					return Fail(Issues, Doc, Child, TEXT("DSK1101"), TEXT("Duplicate declaration: ") + Id);
				}
				Seen.Add(Id);
			}
		}
		return true;
	}

	// Preserve formulas as text, but resolve names and reject cycles without evaluating expressions.
	static bool CheckExpressions(const FReader& Reader, const FDreamSkillDefinition& Skill)
	{
		const FDocument& Doc = Reader.Doc;
		TSet<FName> Snapshots;
		for (const auto& Action : Skill.Actions)
		{
			for (const auto& Pair : Action.Snapshot) { Snapshots.Add(Pair.Key); }
		}
		TMap<FName, TArray<FName>> Users;
		TMap<FName, int32> Pending;
		for (const auto& Pair : Skill.Parameters) { Pending.Add(Pair.Key, 0); }
		for (const FNode& Node : Doc.Nodes)
		{
			const FValue V(Doc, Node.Kind == ENodeKind::Transition ? Node.GuardSpan : Node.ValueSpan);
			for (int32 I = 0; I + 2 < V.Num(); ++I)
			{
				const bool bParam = V[I].IsIdentifier(TEXT("Params"));
				if ((!bParam && !V[I].IsIdentifier(TEXT("Snapshot"))) || V[I+1].Text != TEXT(".")
					|| (I > 0 && V[I-1].Text == TEXT("."))) { continue; }
				if (V[I+2].Text.Len() >= NAME_SIZE) { return Reader.Invalid(Node, TEXT("Reference too long.")); }
				const FName Name(*V[I+2].Text);
				if (!(bParam ? Skill.Parameters.Contains(Name) : Snapshots.Contains(Name)))
				{
					return Reader.Invalid(Node, TEXT("Unknown reference: ") + V[I].Text + TEXT(".") + V[I+2].Text);
				}
				if (bParam && Node.Kind == ENodeKind::Parameter)
				{
					const FName User(*Node.Name);
					Users.FindOrAdd(Name).Add(User);
					++Pending.FindChecked(User);
				}
			}
		}
		TArray<FName> Ready;
		for (const auto& Pair : Pending) { if (Pair.Value == 0) { Ready.Add(Pair.Key); } }
		for (int32 I = 0; I < Ready.Num(); ++I)
		{
			if (const auto* List = Users.Find(Ready[I]))
			{
				for (FName User : *List)
				{
					if (--Pending.FindChecked(User) == 0) { Ready.Add(User); }
				}
			}
		}
		if (Ready.Num() != Pending.Num())
		{
			for (const FNode& Node : Doc.Nodes)
			{
				if (Node.Kind == ENodeKind::Parameter && Pending.FindRef(FName(*Node.Name)) > 0)
				{
					return Reader.Invalid(Node, TEXT("Cyclic parameter dependency."));
				}
			}
		}
		return true;
	}

	bool FReader::CheckReferences(const FDreamSkillDefinition& Skill) const
	{
		const FNode& Root = Doc.Nodes[Doc.Root];
		auto Missing = [&](const FNode& Node, const FString& Name)
		{
			return Fail(Issues, Doc, Node, TEXT("DSK2101"), TEXT("Unresolved reference: ") + Name);
		};
		if (!Skill.FindAction(Skill.Entry)) { return Missing(Root, TEXT("Entry ") + Skill.Entry.ToString()); }
		if (!CheckExpressions(*this, Skill)) { return false; }

		for (int32 Index : Root.Children)
		{
			const FNode& Source = Doc.Nodes[Index];
			if (Source.Kind != ENodeKind::Action) { continue; }
			const auto* Owner = Skill.FindAction(FName(*Source.Name));
			if (!Owner) { return Missing(Source, Source.Name); }
			TSet<FName> Grants;
			for (int32 Child : Source.Children)
			{
				const FNode& Member = Doc.Nodes[Child];
				if (Member.Kind != ENodeKind::Timeline) { continue; }
				for (int32 TrackIndex : Member.Children)
				{
					const FNode& Track = Doc.Nodes[TrackIndex];
					for (int32 ClipIndex : Track.Children)
					{
						const FNode& Clip = Doc.Nodes[ClipIndex];
						const FValue V(Doc, Clip.ValueSpan);
						if (Clip.Name == TEXT("detect") || (Track.Name == TEXT("projectile") && Clip.Name == TEXT("spawn")))
						{
							if (!V.Num() || !V[0].Is(ETokenKind::Identifier) || V[0].Text.Len() >= NAME_SIZE)
							{
								return Invalid(Clip, TEXT("Expected a hit or projectile name."));
							}
							const FName Id(*V[0].Text);
							const bool bKnown = Clip.Name == TEXT("detect") ? Skill.FindHit(Id) != nullptr
								: Skill.Projectiles.ContainsByPredicate([Id](const auto& P) { return P.Id == Id; });
							if (!bKnown) { return Missing(Clip, V[0].Text); }
						}
						for (int32 I = 0; I + 1 < V.Num(); ++I)
						{
							if (V[I].IsIdentifier(TEXT("grant")) && V[I+1].Text.Len() < NAME_SIZE) { Grants.Add(FName(*V[I+1].Text)); }
						}
					}
				}
			}
			for (int32 Child : Source.Children)
			{
				const FNode& Member = Doc.Nodes[Child];
				if (Member.Kind == ENodeKind::Handler)
				{
					const FName Subject(*Member.Name);
					const bool bKnown = Member.Keyword == TEXT("OnHit")
						? Owner->HitEvents.ContainsByPredicate([Subject](const auto& E) { return E.Hit == Subject; })
						: Grants.Contains(Subject);
					if (!bKnown) { return Missing(Member, Member.Name); }
				}
				for (int32 EdgeIndex : Member.Children)
				{
					const FNode& Edge = Doc.Nodes[EdgeIndex];
					if (Edge.Kind != ENodeKind::Transition) { continue; }
					for (const FString* Target : { &Edge.Destination, &Edge.Fallback })
					{
						if (!Target->IsEmpty() && *Target != TEXT("End") && !Target->Contains(TEXT(".")) && !Skill.FindAction(FName(**Target)))
						{
							return Missing(Edge, *Target);
						}
					}
					if (!Edge.Window.IsEmpty() && !Owner->FindWindow(FName(*Edge.Window))) { return Missing(Edge, Edge.Window); }
				}
			}
		}
		return true;
	}
}

namespace UE::DreamSkill::Compiler
{
	bool LowerSkill(const Lang::FDocument& Doc, int32 FrameRate, FDreamSkillDefinition& Out, TArray<FIssue>& Issues)
	{
		if (!Doc.Nodes.IsValidIndex(Doc.Root))
		{
			Issues.Add(FIssue{Doc.FilePath, {TEXT("DSK4101"), TEXT("Missing skill document."), {}}});
			return false;
		}
		const Lang::FNode& Root = Doc.Nodes[Doc.Root];
		if (Root.Kind != Lang::ENodeKind::Skill || !Root.Base.IsEmpty())
		{
			return Fail(Issues, Doc, Root, TEXT("DSK4101"), TEXT("Expected an expanded skill document."));
		}
		FDreamSkillDefinition Candidate;
		const Lowering::FReader Reader{Doc, FrameRate, Issues};
		if (!Lowering::CheckNames(Doc, Issues) || !Reader.Read(Candidate) || !Reader.CheckReferences(Candidate)) { return false; }
		FString Error;
		if (!Candidate.Validate(Error)) { return Fail(Issues, Doc, Root, TEXT("DSK4101"), MoveTemp(Error)); }
		Out = MoveTemp(Candidate);
		return true;
	}
}
