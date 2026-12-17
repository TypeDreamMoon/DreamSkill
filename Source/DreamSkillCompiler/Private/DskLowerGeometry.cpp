// Copyright DreamMoon. All Rights Reserved.

#include "DskLowerPrivate.h"
#include "Algo/BinarySearch.h"

namespace UE::DreamSkill::Compiler::Lowering
{
	FValue::FValue(const FDocument& Doc, FSpan Span)
	{
		int32 Index = Algo::LowerBoundBy(Doc.Tokens, Span.Offset, [](const FToken& Token) { return Token.Span.Offset; });
		for (; Index < Doc.Tokens.Num() && Doc.Tokens[Index].Span.Offset < Span.End(); ++Index)
		{
			if (!Doc.Tokens[Index].IsTrivia()) { Parts.Add(&Doc.Tokens[Index]); }
		}
	}

	bool FValue::Name(FName& Out, bool bQualified) const
	{
		if ((!bQualified && Num() != 1) || Num() % 2 == 0) { return false; }
		FString Value;
		for (int32 I = 0; I < Num(); ++I)
		{
			const FToken& Token = *Parts[I];
			if (I % 2 ? Token.Text != TEXT(".") : !Token.Is(ETokenKind::Identifier)) { return false; }
			Value += Token.Text;
		}
		if (Value.Len() >= NAME_SIZE) { return false; }
		Out = FName(*Value);
		return !Out.IsNone();
	}

	bool FValue::Number(float& Out, const TCHAR* Unit) const
	{
		if (Num() != 1 || !Parts[0]->Is(ETokenKind::Number) || Parts[0]->Unit != Unit || Parts[0]->Number > TNumericLimits<float>::Max()) { return false; }
		Out = static_cast<float>(Parts[0]->Number);
		return true;
	}

	bool FValue::Time(int32& Out, int32 FrameRate, int32 Index) const
	{
		if (!Parts.IsValidIndex(Index) || !Parts[Index]->Is(ETokenKind::Number)) { return false; }
		const FToken& Token = *Parts[Index];
		double Ms = Token.Number;
		if (Token.Unit == TEXT("s")) { Ms *= 1000.; }
		else if (Token.Unit == TEXT("f") && FrameRate > 0) { Ms *= 1000. / FrameRate; }
		else if (Token.Unit != TEXT("ms")) { return false; }
		if (!FMath::IsFinite(Ms) || Ms > MAX_int32) { return false; }
		Out = static_cast<int32>(FMath::RoundToInt64(Ms));
		return Ms == 0. || Out > 0;
	}

	bool FReader::Invalid(const FNode& Node, const FString& What) const
	{
		return Fail(Issues, Doc, Node, TEXT("DSK4101"), FString::Printf(TEXT("%s: %s"), *Node.Name, *What));
	}

	static bool HalfExtent(const FValue& V, FVector& Out)
	{
		if (V.Num() != 7 || V[0].Text != TEXT("(") || V[2].Text != TEXT(",") || V[4].Text != TEXT(",") || V[6].Text != TEXT(")"))
		{
			return false;
		}
		for (int32 I = 0; I < 3; ++I)
		{
			const FToken& Axis = V[1 + 2 * I];
			if (!Axis.Is(ETokenKind::Number) || Axis.Unit != TEXT("cm") || Axis.Number <= 0.) { return false; }
			Out[I] = Axis.Number;
		}
		return true;
	}

	bool FReader::Hit(const FNode& Node, FDreamSkillHitDefinition& Out) const
	{
		using EShape = EDreamSkillHitShape;
		Out.Id = FName(*Node.Name);
		bool bShape = false;
		for (int32 Child : Node.Children)
		{
			const FNode& Field = Doc.Nodes[Child];
			if (Field.Kind != ENodeKind::Field) { return Invalid(Field, TEXT("Expected a hit field.")); }
			const FValue V(Doc, Field.ValueSpan);
			const FStringView K(Field.Name);
			const FString Text = Doc.Slice(Field.ValueSpan);
			bool bValid = true;
			if (K.Equals(TEXT("Shape")))
			{
				bShape = true;
				if (Text.Equals(TEXT("Sphere"), ESearchCase::CaseSensitive)) { Out.Shape = EShape::Sphere; }
				else if (Text.Equals(TEXT("Capsule"), ESearchCase::CaseSensitive)) { Out.Shape = EShape::Capsule; }
				else if (Text.Equals(TEXT("Box"), ESearchCase::CaseSensitive)) { Out.Shape = EShape::Box; }
				else if (Text.Equals(TEXT("SocketSweep"), ESearchCase::CaseSensitive)) { Out.Shape = EShape::SocketSweep; }
				else { bValid = false; }
			}
			else if (K.Equals(TEXT("Origin"))) { bValid = V.Name(Out.Origin); }
			else if (K.Equals(TEXT("Socket"))) { bValid = V.Name(Out.Socket); }
			else if (K.Equals(TEXT("From"))) { bValid = V.Name(Out.From); }
			else if (K.Equals(TEXT("To"))) { bValid = V.Name(Out.To); }
			else if (K.Equals(TEXT("Filter"))) { bValid = V.Name(Out.Filter); }
			else if (K.Equals(TEXT("Effect"))) { bValid = V.Name(Out.Effect, true); }
			else if (K.Equals(TEXT("Power"))) { Out.Power = Text; }
			else if (K.Equals(TEXT("Radius"))) { bValid = V.Number(Out.RadiusCm, TEXT("cm")) && Out.RadiusCm > 0.f; }
			else if (K.Equals(TEXT("HalfHeight"))) { bValid = V.Number(Out.HalfHeightCm, TEXT("cm")) && Out.HalfHeightCm > 0.f; }
			else if (K.Equals(TEXT("HalfExtent"))) { bValid = HalfExtent(V, Out.HalfExtentCm); }
			else if (K.Equals(TEXT("Samples")))
			{
				bValid = V.Num() == 1 && V[0].Is(ETokenKind::Number) && V[0].Unit.IsEmpty() && V[0].Number >= 1.
					&& V[0].Number <= MAX_int32 && V[0].Number == static_cast<int32>(V[0].Number);
				if (bValid) { Out.Samples = static_cast<int32>(V[0].Number); }
			}
			else if (K.Equals(TEXT("Policy")))
			{
				bValid = Text.Equals(TEXT("OncePerTarget"), ESearchCase::CaseSensitive) || (V.Num() == 4 && V[0].IsIdentifier(TEXT("Interval"))
					&& V[1].Text == TEXT("(") && V[3].Text == TEXT(")") && V.Time(Out.RepeatIntervalMs, FrameRate, 2) && Out.RepeatIntervalMs > 0);
			}
			else { return Invalid(Field, TEXT("Unknown hit field.")); }
			if (!bValid) { return Invalid(Field, TEXT("Invalid hit value or unit.")); }
		}
		return bShape || Invalid(Node, TEXT("Missing hit Shape."));
	}

	bool FReader::Projectile(const FNode& Node, FDreamSkillProjectile& Out) const
	{
		Out.Id = FName(*Node.Name);
		for (int32 Child : Node.Children)
		{
			const FNode& Field = Doc.Nodes[Child];
			if (Field.Kind != ENodeKind::Field) { return Invalid(Field, TEXT("Expected a projectile field.")); }
			const FValue V(Doc, Field.ValueSpan);
			const FStringView K(Field.Name);
			bool bValid = true;
			if (K.Equals(TEXT("Actor"))) { bValid = V.Name(Out.Actor, true); }
			else if (K.Equals(TEXT("Filter"))) { bValid = V.Name(Out.Filter); }
			else if (K.Equals(TEXT("Effect"))) { bValid = V.Name(Out.Effect, true); }
			else if (K.Equals(TEXT("Power"))) { Out.Power = Doc.Slice(Field.ValueSpan); }
			else if (K.Equals(TEXT("Speed"))) { bValid = V.Number(Out.SpeedCmPerSecond, TEXT("cm/s")) && Out.SpeedCmPerSecond > 0.f; }
			else if (K.Equals(TEXT("Lifetime"))) { bValid = V.Num() == 1 && V.Time(Out.LifetimeMs, FrameRate) && Out.LifetimeMs > 0; }
			else if (K.Equals(TEXT("Policy"))) { bValid = V.Name(Out.Policy) && (Out.Policy == TEXT("FirstTarget") || Out.Policy == TEXT("OncePerTarget")); }
			else { return Invalid(Field, TEXT("Unknown projectile field.")); }
			if (!bValid) { return Invalid(Field, TEXT("Invalid projectile value or unit.")); }
		}
		return (!Out.Actor.IsNone() && Out.SpeedCmPerSecond > 0.f && Out.LifetimeMs > 0)
			|| Invalid(Node, TEXT("A projectile requires Actor, Speed and Lifetime."));
	}
}
