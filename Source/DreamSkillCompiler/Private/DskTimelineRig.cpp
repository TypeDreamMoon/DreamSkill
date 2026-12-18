// Copyright DreamMoon. All Rights Reserved.

#include "DskTimelineClock.h"

namespace UE::DreamSkill::Compiler::Timeline
{
	namespace RigSyntax
	{
		static bool Scalar(const FWords& Words, int32& I, const TCHAR* Unit, double& Out)
		{
			const bool bNegative = Words.Symbol(I, TEXT("-"));
			if (bNegative) { ++I; }
			if (I >= Words.Num() || !Words[I].Is(ETokenKind::Number) || !Words[I].Unit.Equals(Unit, ESearchCase::CaseSensitive)
				|| !FMath::IsFinite(Words[I].Number) || Words[I].Number > MAX_flt) { return false; }
			Out = (bNegative ? -1. : 1.) * Words[I++].Number;
			return true;
		}

		static bool Number(const FWords& Words, const TCHAR* Unit, float& Out)
		{
			int32 I = 0;
			double Value;
			if (!Scalar(Words, I, Unit, Value) || I != Words.Num()) { return false; }
			Out = float(Value);
			return true;
		}

		static bool Triple(const FWords& Words, const TCHAR* Unit, double& X, double& Y, double& Z)
		{
			int32 I = 0;
			return Words.Symbol(I++, TEXT("(")) && Scalar(Words, I, Unit, X)
				&& Words.Symbol(I++, TEXT(",")) && Scalar(Words, I, Unit, Y)
				&& Words.Symbol(I++, TEXT(",")) && Scalar(Words, I, Unit, Z)
				&& Words.Symbol(I++, TEXT(")")) && I == Words.Num();
		}

		static bool ReadSetting(const FWords& Words, FStringView Field, FDreamSkillCameraKey& Key)
		{
			if (Field.Equals(TEXT("Position"))) { return Triple(Words, TEXT("cm"), Key.Position.X, Key.Position.Y, Key.Position.Z); }
			if (Field.Equals(TEXT("Rotation"))) { return Triple(Words, TEXT(""), Key.Rotation.Pitch, Key.Rotation.Yaw, Key.Rotation.Roll); }
			if (Field.Equals(TEXT("FOV"))) { return Number(Words, TEXT(""), Key.FOV); }
			if (Field.Equals(TEXT("Focus"))) { return Number(Words, TEXT("cm"), Key.FocusCm); }
			if (Field.Equals(TEXT("Aperture"))) { return Number(Words, TEXT(""), Key.Aperture); }
			if (Field.Equals(TEXT("Orbit"))) { return Number(Words, TEXT(""), Key.OrbitDeg); }
			if (Field.Equals(TEXT("Shake"))) { return Number(Words, TEXT("cm"), Key.ShakeCm); }
			if (Field.Equals(TEXT("Frequency"))) { return Number(Words, TEXT(""), Key.FrequencyHz); }
			if (!Field.Equals(TEXT("Ease")) || Words.Num() != 1) { return false; }
			if (Words.Word(0, TEXT("Linear"))) { Key.Ease = EDreamSkillCameraEase::Linear; }
			else if (Words.Word(0, TEXT("Smooth"))) { Key.Ease = EDreamSkillCameraEase::Smooth; }
			else if (Words.Word(0, TEXT("Step"))) { Key.Ease = EDreamSkillCameraEase::Step; }
			else if (Words.Word(0, TEXT("Rail"))) { Key.Ease = EDreamSkillCameraEase::Rail; }
			else { return false; }
			return true;
		}
	}

	bool FClock::ReadRig(const FNode& Group, FDreamSkillAction& Result) const
	{
		auto Reject = [&](const FNode& Node, const FString& Reason)
		{
			return Fail(Issues, Doc, Node, TEXT("DSK4104"), Reason);
		};
		FDreamSkillCameraRig Rig;
		Rig.bEnabled = true;
		const FNode* Keys = nullptr;
		const FNode* Pivot = nullptr;
		bool bAnchor = false;
		for (int32 Child : Group.Children)
		{
			const FNode& Node = Doc.Nodes[Child];
			const FStringView Name(Node.Name);
			if (Node.Kind == ENodeKind::Group && Name.Equals(TEXT("Keys"))) { Keys = &Node; continue; }
			if (Node.Kind != ENodeKind::Field) { return Reject(Node, TEXT("Expected CameraRig fields and a Keys block.")); }
			const FWords W(Doc, Node.ValueSpan);
			if (Name.Equals(TEXT("Pivot")))
			{
				if (!RigSyntax::Triple(W, TEXT("cm"), Rig.Pivot.X, Rig.Pivot.Y, Rig.Pivot.Z))
				{
					return Reject(Node, TEXT("CameraRig.Pivot needs three distances in cm."));
				}
				Pivot = &Node;
			}
			else if (Name.Equals(TEXT("Anchor")) || Name.Equals(TEXT("LookAt")))
			{
				if (W.Num() != 1 || !W.Id(0) || W[0].Text.Len() >= NAME_SIZE)
				{
					return Reject(Node, TEXT("Expected a camera role identifier: ") + Node.Name);
				}
				if (Name.Equals(TEXT("Anchor")))
				{
					Rig.Anchor = FName(*W[0].Text);
					bAnchor = true;
					if (Rig.Anchor.IsNone()) { return Reject(Node, TEXT("CameraRig.Anchor cannot be None.")); }
				}
				else { Rig.LookAt = FName(*W[0].Text); }
			}
			else { return Reject(Node, TEXT("Unknown CameraRig field: ") + Node.Name); }
		}
		if (!bAnchor || !Keys) { return Reject(Group, TEXT("CameraRig requires Anchor and Keys.")); }
		if (Keys->Children.Num() < 2) { return Reject(*Keys, TEXT("CameraRig needs at least two keys.")); }
		const int32 End = Result.View.RecoverMs;
		FString Error;
		for (int32 Index : Keys->Children)
		{
			const FNode& Node = Doc.Nodes[Index];
			if (Node.Kind != ENodeKind::Group || Node.Name.Len() >= NAME_SIZE) { return Reject(Node, TEXT("Expected a named camera key block.")); }
			FDreamSkillCameraKey Key;
			Key.Id = FName(*Node.Name);
			TMap<FName, const FNode*> Fields;
			for (int32 Child : Node.Children)
			{
				const auto& Field = Doc.Nodes[Child];
				if (Field.Kind != ENodeKind::Field || Field.Name.Len() >= NAME_SIZE) { return Reject(Field, TEXT("Expected a camera key field.")); }
				const FName Id(*Field.Name);
				if (Fields.Contains(Id)) { return Reject(Field, TEXT("Repeated camera key field: ") + Field.Name); }
				Fields.Add(Id, &Field);
				if (Field.Name.Equals(TEXT("Time"), ESearchCase::CaseSensitive))
				{
					if (!Endpoint(Field, Field.ValueSpan, Key.TimeMs)) { return false; }
				}
				else if (!RigSyntax::ReadSetting(FWords(Doc, Field.ValueSpan), Field.Name, Key))
				{
					return Reject(Field, TEXT("Unknown field, invalid value or wrong unit: CameraRig.Keys.") + Node.Name + TEXT(".") + Field.Name);
				}
			}
			const FNode* Time = Fields.FindRef(TEXT("Time"));
			if (!Time || !Fields.Contains(TEXT("Position"))) { return Reject(Node, TEXT("Each camera key requires Time and Position.")); }
			if (Rig.Keys.IsEmpty() ? Key.TimeMs != 0 : Key.TimeMs <= Rig.Keys.Last().TimeMs)
			{
				return Reject(*Time, TEXT("Camera keys must start at zero and strictly increase at millisecond precision."));
			}
			FName Invalid;
			if (!Key.Validate(End, Error, &Invalid))
			{
				const FNode* Site = Fields.FindRef(Invalid);
				return Reject(Site ? *Site : Node, Error);
			}
			if (Rig.LookAt == Rig.Anchor && Key.Position.Equals(Rig.Pivot, UE_KINDA_SMALL_NUMBER))
			{
				return Reject(*Fields.FindChecked(TEXT("Position")), TEXT("CameraRig cannot look at its own position."));
			}
			Rig.Keys.Add(MoveTemp(Key));
		}
		if (!Rig.Validate(End, Error)) { return Reject(Pivot ? *Pivot : Group, Error); }
		Result.CameraRig = MoveTemp(Rig);
		return true;
	}
}
