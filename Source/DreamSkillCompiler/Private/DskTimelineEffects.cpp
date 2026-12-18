// Copyright DreamMoon. All Rights Reserved.

#include "DskTimelineClock.h"
#include "DskTimelineNumbers.h"

namespace UE::DreamSkill::Compiler::Timeline
{
	namespace EffectSyntax
	{
		static bool Setting(const FWords& W, FStringView Key, FDreamSkillEffect& Effect)
		{
			using EKind = EDreamSkillEffectKind;
			using ELayer = EDreamSkillEffectLayer;
			if (Key.Equals(TEXT("Strength"))) { return Numbers::Number(W, TEXT(""), Effect.Strength); }
			if (Key.Equals(TEXT("Rate"))) { return Numbers::Number(W, TEXT(""), Effect.Rate); }
			if (Key.Equals(TEXT("Radius"))) { return Numbers::Number(W, TEXT("cm"), Effect.Radius) || Numbers::Number(W, TEXT(""), Effect.Radius); }
			if (Key.Equals(TEXT("Color")))
			{
				double R, G, B;
				if (!Numbers::Triple(W, TEXT(""), R, G, B)) { return false; }
				Effect.Color = FLinearColor(float(R), float(G), float(B));
				return true;
			}
			if (W.Num() != 1 || !W.Id(0) || W[0].Text.Len() >= NAME_SIZE) { return false; }
			if (Key.Equals(TEXT("Kind")))
			{
				if (W.Word(0, TEXT("Niagara"))) { Effect.Kind = EKind::Niagara; }
				else if (W.Word(0, TEXT("Material"))) { Effect.Kind = EKind::Material; }
				else if (W.Word(0, TEXT("Light"))) { Effect.Kind = EKind::Light; }
				else if (W.Word(0, TEXT("Screen"))) { Effect.Kind = EKind::Screen; }
				else if (W.Word(0, TEXT("Sound"))) { Effect.Kind = EKind::Sound; }
				else if (W.Word(0, TEXT("Music"))) { Effect.Kind = EKind::Music; }
				else { return false; }
			}
			else if (Key.Equals(TEXT("Layer")))
			{
				if (W.Word(0, TEXT("Battlefield"))) { Effect.Layer = ELayer::Battlefield; }
				else if (W.Word(0, TEXT("Realm"))) { Effect.Layer = ELayer::Realm; }
				else if (W.Word(0, TEXT("Both"))) { Effect.Layer = ELayer::Both; }
				else { return false; }
			}
			else if (Key.Equals(TEXT("Budget")))
			{
				if (!W.Word(0, TEXT("true")) && !W.Word(0, TEXT("false"))) { return false; }
				Effect.bBudget = W.Word(0, TEXT("true"));
			}
			else if (Key.Equals(TEXT("Role"))) { Effect.Role = FName(*W[0].Text); }
			else if (Key.Equals(TEXT("Asset"))) { Effect.Asset = FName(*W[0].Text); }
			else if (Key.Equals(TEXT("Socket"))) { Effect.Socket = FName(*W[0].Text); }
			else if (Key.Equals(TEXT("Parameter"))) { Effect.Parameter = FName(*W[0].Text); return !Effect.Parameter.IsNone(); }
			else { return false; }
			return true;
		}
	}

	bool FClock::ReadEffects(const FNode& Group, FDreamSkillAction& Result) const
	{
		auto Reject = [&](const FNode& Node, const FString& Reason)
		{
			return Fail(Issues, Doc, Node, TEXT("DSK4106"), Reason);
		};
		if (!Result.View.bEnabled) { return Reject(Group, TEXT("Effects requires a View block.")); }
		if (Group.Children.IsEmpty()) { return Reject(Group, TEXT("Expected a named effect block.")); }
		TSet<FName> Ids;
		for (int32 Index : Group.Children)
		{
			const FNode& Node = Doc.Nodes[Index];
			if (Node.Kind != ENodeKind::Group || Node.Name.Len() >= NAME_SIZE) { return Reject(Node, TEXT("Expected a named effect block.")); }
			FDreamSkillEffect Effect;
			Effect.Id = FName(*Node.Name);
			if (Ids.Contains(Effect.Id)) { return Reject(Node, TEXT("Duplicate effect ID: ") + Node.Name); }
			Ids.Add(Effect.Id);
			TMap<FName, const FNode*> Fields;
			for (int32 Child : Node.Children)
			{
				const FNode& Field = Doc.Nodes[Child];
				if (Field.Kind != ENodeKind::Field || Field.Name.Len() >= NAME_SIZE) { return Reject(Field, TEXT("Expected an effect field.")); }
				const FName Id(*Field.Name);
				if (Fields.Contains(Id)) { return Reject(Field, TEXT("Duplicate effect field: ") + Field.Name); }
				Fields.Add(Id, &Field);
				const FStringView Key(Field.Name);
				if (Key.Equals(TEXT("Start")) || Key.Equals(TEXT("End")))
				{
					if (!Endpoint(Field, Field.ValueSpan, Id == TEXT("Start") ? Effect.StartMs : Effect.EndMs)) { return false; }
				}
				else if (Key.Equals(TEXT("FadeIn")) || Key.Equals(TEXT("FadeOut")))
				{
					const FWords W(Doc, Field.ValueSpan);
					double Ms;
					if (W.Num() != 1 || !Interval(W[0], Ms) || (Ms > 0. && Ms < 0.5))
					{
						return Reject(Field, TEXT("Expected a nonnegative fade duration in ms, s or frames."));
					}
					int32& Fade = Id == TEXT("FadeIn") ? Effect.FadeInMs : Effect.FadeOutMs;
					Fade = int32(FMath::RoundToInt64(Ms));
				}
				else if (!Key.Equals(TEXT("Offset")) && !EffectSyntax::Setting(FWords(Doc, Field.ValueSpan), Key, Effect))
				{
					return Reject(Field, TEXT("Unknown field, invalid value or wrong unit: Effects.") + Node.Name + TEXT(".") + Field.Name);
				}
			}
			for (const TCHAR* Key : { TEXT("Kind"), TEXT("Start"), TEXT("End") })
			{
				if (!Fields.Contains(FName(Key))) { return Reject(Node, TEXT("Missing Effects.") + Node.Name + TEXT(".") + Key); }
			}
			// Screen offsets are UVs. Resolve after Kind irrespective of declaration order.
			const bool bScreen = Effect.Kind == EDreamSkillEffectKind::Screen;
			if (bScreen && Effect.Parameter.IsNone()) { Effect.Parameter = TEXT("Impact"); }
			if (const FNode* Offset = Fields.FindRef(TEXT("Offset")))
			{
				const FWords W(Doc, Offset->ValueSpan);
				FVector& V = Effect.Offset;
				if (!Numbers::Triple(W, bScreen ? TEXT("") : TEXT("cm"), V.X, V.Y, V.Z))
				{
					return Reject(*Offset, bScreen ? TEXT("Expected a unitless screen offset.") : TEXT("Expected three distances in cm."));
				}
			}
			FString Error;
			FName Invalid;
			if (!Effect.Validate(Result, Error, &Invalid))
			{
				const FNode* Site = Fields.FindRef(Invalid);
				return Reject(Site ? *Site : Node, Error);
			}
			Result.Effects.Add(MoveTemp(Effect));
		}
		return true;
	}
}
