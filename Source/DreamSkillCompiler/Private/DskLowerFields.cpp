// Copyright DreamMoon. All Rights Reserved.

#include "DskLowerPrivate.h"
#include "DskTimeline.h"

namespace UE::DreamSkill::Compiler::Lowering
{
	static bool Tags(const FValue& V, TArray<FName>& Names, FGameplayTagContainer& Registered)
	{
		if (V.Num() < 2 || V[0].Text != TEXT("[") || V[V.Num()-1].Text != TEXT("]")) { return false; }
		int32 I = 1;
		while (I < V.Num() - 1)
		{
			FString Path;
			do
			{
				if (!V[I].Is(ETokenKind::Identifier)) { return false; }
				Path += V[I++].Text;
				if (V[I].Text != TEXT(".")) { break; }
				Path += V[I++].Text;
			} while (I < V.Num());
			if (Path.Len() >= NAME_SIZE) { return false; }
			const FName Name(*Path);
			if (Name.IsNone() || Names.Contains(Name)) { return false; }
			Names.Add(Name);
			const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(Name, false);
			if (Tag.IsValid()) { Registered.AddTag(Tag); }
			if (I < V.Num()-1 && (V[I++].Text != TEXT(",") || I == V.Num()-1)) { return false; }
		}
		return true;
	}

	bool FReader::Cost(const FNode& GroupNode, TMap<FName, float>& Out) const
	{
		for (int32 Child : GroupNode.Children)
		{
			const FNode& Field = Doc.Nodes[Child];
			float Value = 0.f;
			if (Field.Kind != ENodeKind::Field || !FValue(Doc, Field.ValueSpan).Number(Value, TEXT("")))
			{
				return Invalid(Field, TEXT("Cost requires a nonnegative scalar amount."));
			}
			Out.Add(FName(*Field.Name), Value);
		}
		return true;
	}

	bool FReader::Group(const FNode& Node, FDreamSkillDefinition& Out) const
	{
		const FStringView Key(Node.Name);
		if (Key.Equals(TEXT("Cost"))) { return Cost(Node, Out.Cost); }
		const bool bParams = Key.Equals(TEXT("Params"));
		const bool bRequire = Key.Equals(TEXT("Require"));
		if (!bParams && !bRequire && !Key.Equals(TEXT("Trigger"))) { return Invalid(Node, TEXT("Unknown skill group.")); }
		for (int32 Child : Node.Children)
		{
			const FNode& Field = Doc.Nodes[Child];
			const FStringView K(Field.Name);
			const FName Id(*Field.Name);
			const FString Text = Doc.Slice(Field.ValueSpan);
			const FValue V(Doc, Field.ValueSpan);
			if (Field.Kind != (bParams ? ENodeKind::Parameter : ENodeKind::Field)) { return Invalid(Field, TEXT("Expected a field.")); }
			if (bParams)
			{
				Out.Parameters.Add(Id, Text);
				Out.ParameterTypes.Add(Id, FName(*Field.Type));
			}
			else if (bRequire)
			{
				if (K.Equals(TEXT("Blocked")))
				{
					if (!Tags(V, Out.BlockedTagNames, Out.BlockedTags)) { return Invalid(Field, TEXT("Expected a list of blocked tags.")); }
				}
				else if (K.Equals(TEXT("MaxDistance")))
				{
					float Distance = 0.f;
					if (!V.Number(Distance, TEXT("cm"))) { return Invalid(Field, TEXT("Expected a distance in cm.")); }
				}
				else if (!K.Equals(TEXT("Target")) && !K.Equals(TEXT("When"))) { return Invalid(Field, TEXT("Unknown requirement.")); }
				Out.Requirements.Add(Id, Text);
			}
			else
			{
				if (K.Equals(TEXT("Chance")))
				{
					float Chance = 0.f;
					if (!V.Number(Chance, TEXT("")) || Chance > 1.f) { return Invalid(Field, TEXT("Chance must be in [0, 1].")); }
				}
				else if (!K.Equals(TEXT("On")) && !K.Equals(TEXT("When")) && !K.Equals(TEXT("Dedup")))
				{
					return Invalid(Field, TEXT("Unknown trigger field."));
				}
				Out.Trigger.Add(Id, Text);
			}
		}
		return !Key.Equals(TEXT("Trigger")) || Out.Trigger.Contains(TEXT("On")) || Invalid(Node, TEXT("Trigger requires On."));
	}

	static bool Transition(const FNode& Node, const FDocument& Doc, FDreamSkillTransition& Edge)
	{
		Edge.Id = FName(*Node.Name);
		Edge.Target = FName(*Node.Destination);
		Edge.Trigger = FName(*Node.Trigger);
		Edge.Window = FName(*Node.Window);
		Edge.Fallback = FName(*Node.Fallback);
		Edge.Guard = Doc.Slice(Node.GuardSpan);
		Edge.SourceFile = Node.OriginFile.IsEmpty() ? Doc.FilePath : Node.OriginFile;
		Edge.SourceLine = Node.OriginFile.IsEmpty() ? Node.Span.Line : Node.OriginSpan.Line;
		const FStringView P(Node.Priority);
		if (P.IsEmpty() || P.Equals(TEXT("Normal"))) { Edge.Priority = EDreamSkillPriority::Normal; }
		else if (P.Equals(TEXT("Low"))) { Edge.Priority = EDreamSkillPriority::Low; }
		else if (P.Equals(TEXT("Medium"))) { Edge.Priority = EDreamSkillPriority::Medium; }
		else if (P.Equals(TEXT("High"))) { Edge.Priority = EDreamSkillPriority::High; }
		else if (P.Equals(TEXT("Critical"))) { Edge.Priority = EDreamSkillPriority::Critical; }
		else { return false; }
		return true;
	}

	bool FReader::Action(int32 Index, FDreamSkillAction& Out) const
	{
		const FNode& Node = Doc.Nodes[Index];
		Out.Id = FName(*Node.Name);
		const FNode* PairGroup = nullptr;
		const FNode* SpaceGroup = nullptr;
		const FNode* Instant = nullptr;
		for (int32 Child : Node.Children)
		{
			const FNode& Member = Doc.Nodes[Child];
			if (Member.Kind == ENodeKind::Group && Member.Name == TEXT("Interaction")) { PairGroup = &Member; }
			if (Member.Kind == ENodeKind::Group && Member.Name == TEXT("Space")) { SpaceGroup = &Member; }
			if (Member.Kind == ENodeKind::Field && Member.Name == TEXT("Instant")) { Instant = &Member; }
		}
		if (PairGroup && Instant && Doc.Slice(Instant->ValueSpan) == TEXT("true"))
		{
			return Fail(Issues, Doc, *Instant, TEXT("DSK4102"), TEXT("Interaction cannot be instant."));
		}
		if (!LowerTimeline(Doc, Index, FrameRate, Out, Issues)) { return false; }
		for (int32 Child : Node.Children)
		{
			const FNode& Member = Doc.Nodes[Child];
			const FStringView K(Member.Name);
			if (Member.Kind == ENodeKind::Field)
			{
				if (K.Equals(TEXT("Duration")) || K.Equals(TEXT("Instant")) || K.Equals(TEXT("FrameRate"))) { continue; }
				const FValue V(Doc, Member.ValueSpan);
				if (K.Equals(TEXT("Stage")) && V.Num() == 1 && V[0].Is(ETokenKind::String) && !V[0].Text.IsEmpty()) { Out.Stage = V[0].Text; }
				else if (!(K.Equals(TEXT("StageClock")) && V.Num() == 1 && V[0].IsIdentifier(TEXT("Action"))))
				{
					return Invalid(Member, TEXT("Unknown action field or invalid stage binding."));
				}
			}
			else if (&Member == SpaceGroup || Member.Kind == ENodeKind::Timeline || (Member.Kind == ENodeKind::Group
				&& (K.Equals(TEXT("Markers")) || K.Equals(TEXT("View")) || K.Equals(TEXT("CameraRig"))
					|| K.Equals(TEXT("Effects")) || K.Equals(TEXT("Tracks"))))) { continue; }
			else if (Member.Kind == ENodeKind::Handler || (Member.Kind == ENodeKind::Group && K.Equals(TEXT("Execute"))))
			{
				auto& Handler = Out.Handlers.AddDefaulted_GetRef();
				Handler.Event = FName(*Member.Keyword);
				Handler.Once = FName(*Member.Type);
				if (Member.Kind == ENodeKind::Handler) { Handler.Subject = FName(*Member.Name); }
				for (int32 CallIndex : Member.Children)
				{
					const FNode& Call = Doc.Nodes[CallIndex];
					const FStringView Verb(Call.Name);
					if (Call.Kind != ENodeKind::Call || !(Verb.Equals(TEXT("ApplyEffect")) || Verb.Equals(TEXT("SpawnFX"))
						|| Verb.Equals(TEXT("Sound")) || Verb.Equals(TEXT("Shake")) || Verb.Equals(TEXT("HitStop")) || Verb.Equals(TEXT("Emit"))))
					{
						return Invalid(Call, TEXT("Unsupported handler call."));
					}
					Handler.Calls.Add(Doc.Slice(Call.ValueSpan));
				}
			}
			else if (Member.Kind != ENodeKind::Group) { return Invalid(Member, TEXT("Unexpected action member.")); }
			else if (K.Equals(TEXT("Interaction"))) { continue; } // Resolve after roles and handlers, regardless of source order.
			else if (K.Equals(TEXT("Cost")))
			{
				if (!Cost(Member, Out.Cost)) { return false; }
			}
			else if (K.Equals(TEXT("Transitions")))
			{
				for (int32 Edge : Member.Children)
				{
					if (!Transition(Doc.Nodes[Edge], Doc, Out.Transitions.AddDefaulted_GetRef()))
					{
						return Invalid(Doc.Nodes[Edge], TEXT("Unknown transition priority."));
					}
				}
			}
			else if (K.Equals(TEXT("Roles")) || K.Equals(TEXT("Snapshot")))
			{
				for (int32 FieldIndex : Member.Children)
				{
					const FNode& Field = Doc.Nodes[FieldIndex];
					if (Field.Kind != ENodeKind::Field) { return Invalid(Field, TEXT("Expected an assignment.")); }
					if (K.Equals(TEXT("Snapshot"))) { Out.Snapshot.Add(FName(*Field.Name), Doc.Slice(Field.ValueSpan)); }
					else if (!ReadRole(Doc, Field, Out.Roles, Out.RoleDeclarations, Issues)) { return false; }
				}
			}
			else { return Invalid(Member, TEXT("Unknown action group.")); }
		}
		// The camera and role declarations can appear after Space in the source.
		if (SpaceGroup)
		{
			FString Error;
			FName Invalid;
			if (!Out.Space.Validate(Out, Error, &Invalid))
			{
				const FNode* Site = SpaceGroup;
				for (int32 Field : SpaceGroup->Children)
				{
					if (Invalid == FName(*Doc.Nodes[Field].Name)) { Site = &Doc.Nodes[Field]; break; }
				}
				return Fail(Issues, Doc, *Site, TEXT("DSK4105"), MoveTemp(Error));
			}
		}
		return !PairGroup || Interaction(Node, *PairGroup, Out);
	}

	bool FReader::Read(FDreamSkillDefinition& Out) const
	{
		const FNode& Root = Doc.Nodes[Doc.Root];
		Out.SkillId = FName(*Root.Name);
		for (int32 Index : Root.Children)
		{
			const FNode& Node = Doc.Nodes[Index];
			const FStringView K(Node.Name);
			if (Node.Kind == ENodeKind::Field)
			{
				const FValue V(Doc, Node.ValueSpan);
				bool bValid = true;
				if (K.Equals(TEXT("Name")) && V.Num() == 1 && V[0].Is(ETokenKind::String)) { Out.DisplayName = FText::FromString(V[0].Text); }
				else if (K.Equals(TEXT("Entry"))) { bValid = V.Name(Out.Entry); }
				else if (K.Equals(TEXT("Ability"))) { bValid = V.Name(Out.Ability, true); }
				else if (K.Equals(TEXT("Tags"))) { bValid = Tags(V, Out.TagNames, Out.Tags); }
				else if (K.Equals(TEXT("Cooldown"))) { bValid = V.Num() == 1 && V.Time(Out.CooldownMs, FrameRate); }
				else if (K.Equals(TEXT("Type")) && V.Num() == 1 && (V[0].IsIdentifier(TEXT("Passive")) || V[0].IsIdentifier(TEXT("Active"))))
				{
					Out.bPassive = V[0].IsIdentifier(TEXT("Passive"));
				}
				else { return Invalid(Node, TEXT("Unknown skill field or invalid value.")); }
				if (!bValid) { return Invalid(Node, TEXT("Invalid value or unit.")); }
			}
			else if (Node.Kind == ENodeKind::Hit)
			{
				if (!Hit(Node, Out.Hits.AddDefaulted_GetRef())) { return false; }
			}
			else if (Node.Kind == ENodeKind::Projectile)
			{
				if (!Projectile(Node, Out.Projectiles.AddDefaulted_GetRef())) { return false; }
			}
			else if (Node.Kind == ENodeKind::Action)
			{
				if (!Action(Index, Out.Actions.AddDefaulted_GetRef())) { return false; }
			}
			else if (Node.Kind != ENodeKind::Group) { return Invalid(Node, TEXT("Unexpected skill member.")); }
			else if (!Group(Node, Out)) { return false; }
		}
		if (Out.bPassive && Out.Actions.ContainsByPredicate([](const FDreamSkillAction& A) { return A.Pair.bEnabled; }))
		{
			for (int32 Child : Root.Children)
			{
				const auto& Member = Doc.Nodes[Child];
				if (Member.Kind == ENodeKind::Field && Member.Name == TEXT("Type"))
				{
					return Fail(Issues, Doc, Member, TEXT("DSK4102"), TEXT("Interaction cannot be passive."));
				}
			}
		}
		return true;
	}
}
