// Copyright DreamMoon. All Rights Reserved.

#include "DskLowerPrivate.h"

namespace UE::DreamSkill::Compiler::Lowering
{
	bool FReader::Interaction(const FNode& ActionNode, const FNode& GroupNode, FDreamSkillAction& Out) const
	{
		auto& Spec = Out.Pair;
		Spec.bEnabled = true;
		for (int32 Index : GroupNode.Children)
		{
			const FNode& Field = Doc.Nodes[Index];
			const FStringView Key(Field.Name);
			const FValue V(Doc, Field.ValueSpan);
			bool bValid = false;
			if (Field.Kind != ENodeKind::Field)
			{
				return Fail(Issues, Doc, Field, TEXT("DSK4102"), TEXT("Expected an Interaction field assignment."));
			}
			if (Key.Equals(TEXT("Initiator"))) { bValid = V.Name(Spec.Initiator); }
			else if (Key.Equals(TEXT("Receiver"))) { bValid = V.Name(Spec.Receiver); }
			else if (Key.Equals(TEXT("Effect"))) { bValid = V.Name(Spec.Effect, true); }
			else if (Key.Equals(TEXT("InitiatorPose"))) { bValid = V.Name(Spec.InitiatorPose, true); }
			else if (Key.Equals(TEXT("ReceiverPose"))) { bValid = V.Name(Spec.ReceiverPose, true); }
			else if (Key.Equals(TEXT("FromBone"))) { bValid = V.Name(Spec.FromBone); }
			else if (Key.Equals(TEXT("ToBone"))) { bValid = V.Name(Spec.ToBone); }
			else if (Key.Equals(TEXT("Distance"))) { bValid = V.Number(Spec.DistanceCm, TEXT("cm")); }
			else if (Key.Equals(TEXT("MaxDistance"))) { bValid = V.Number(Spec.MaxDistanceCm, TEXT("cm")); }
			else if (Key.Equals(TEXT("MaxHeight"))) { bValid = V.Number(Spec.MaxHeightCm, TEXT("cm")); }
			else if (Key.Equals(TEXT("Travel"))) { bValid = V.Number(Spec.TravelCm, TEXT("cm")); }
			else if (Key.Equals(TEXT("InterruptAfterCommit")))
			{
				bValid = V.Num() == 1 && (V[0].IsIdentifier(TEXT("true")) || V[0].IsIdentifier(TEXT("false")));
				Spec.bInterruptAfterCommit = bValid && V[0].IsIdentifier(TEXT("true"));
			}
			else { return Fail(Issues, Doc, Field, TEXT("DSK4102"), TEXT("Unknown Interaction field: ") + Field.Name); }
			if (!bValid) { return Fail(Issues, Doc, Field, TEXT("DSK4102"), TEXT("Invalid value or unit for Interaction.") + Field.Name); }
		}

		FString Error;
		FName Key;
		if (Spec.Validate(Out, Error, &Key)) { return true; }
		// Keep validation shared with loaded assets, then map the failing constraint back
		// to its authored statement. Fail also maps inherited fields and template sites.
		const FNode* Site = &GroupNode;
		for (int32 Index : GroupNode.Children)
		{
			const FNode& Field = Doc.Nodes[Index];
			if (Key == FName(*Field.Name)) { Site = &Field; break; }
		}
		const bool bMarker = Key == TEXT("Align") || Key == TEXT("Contact") || Key == TEXT("Commit") || Key == TEXT("Release");
		FName Role = NAME_None;
		if (Key == TEXT("Initiator")) { Role = Spec.Initiator; }
		else if (Key == TEXT("Receiver") && Spec.Receiver != Spec.Initiator) { Role = Spec.Receiver; }
		else if (Site == &GroupNode && !bMarker && Out.RoleDeclarations.Contains(Key)) { Role = Key; }
		for (int32 Index : ActionNode.Children)
		{
			const FNode& Member = Doc.Nodes[Index];
			if (Member.Kind == ENodeKind::Timeline)
			{
				for (int32 TrackIndex : Member.Children)
				{
					const auto& Track = Doc.Nodes[TrackIndex];
					if (Key == FName(*Track.Name) && Track.Children.Num()) { Site = &Doc.Nodes[Track.Children[0]]; break; }
				}
			}
			else if ((Member.Kind == ENodeKind::Handler || Member.Keyword == TEXT("Execute")) && Key == FName(*Member.Keyword))
			{
				Site = &Member;
			}
			else if (Member.Kind == ENodeKind::Group && ((bMarker && Member.Name == TEXT("Markers"))
				|| (!Role.IsNone() && Member.Name == TEXT("Roles"))))
			{
				if (bMarker) { Site = &Member; }
				for (int32 Child : Member.Children)
				{
					const auto& Field = Doc.Nodes[Child];
					if ((bMarker ? Key : Role) == FName(*Field.Name)) { Site = &Field; break; }
				}
			}
		}
		return Fail(Issues, Doc, *Site, TEXT("DSK4102"), MoveTemp(Error));
	}
}
