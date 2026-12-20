// Copyright DreamMoon. All Rights Reserved.

#include "DskTimelineClock.h"

#include "Algo/BinarySearch.h"

namespace UE::DreamSkill::Compiler::Timeline
{
	FWords::FWords(const FDocument& Doc, FSpan Span)
	{
		const int32 Begin = Algo::LowerBoundBy(Doc.Tokens, Span.Offset, [](const FToken& Token) { return Token.Span.Offset; });
		for (int32 I = Begin; I < Doc.Tokens.Num() && Doc.Tokens[I].Span.Offset < Span.End(); ++I)
		{
			if (!Doc.Tokens[I].IsTrivia()) { Tokens.Add(&Doc.Tokens[I]); }
		}
	}

	bool FClock::Interval(const FToken& Value, double& Ms, bool bAllowPercent) const
	{
		if (!Value.Is(ETokenKind::Number)) { return false; }
		if (Value.Unit == TEXT("s")) { Ms = Value.Number * 1000.0; }
		else if (Value.Unit == TEXT("ms")) { Ms = Value.Number; }
		else if (Value.Unit == TEXT("f") && Rate > 0) { Ms = Value.Number * 1000.0 / Rate; }
		else if (Value.Unit == TEXT("%") && bAllowPercent) { Ms = Duration * Value.Number / 100.0; }
		else { return false; }
		return FMath::IsFinite(Ms) && Ms >= 0.0 && Ms <= MAX_int32;
	}

	bool FClock::Read(const FNode& Node, FSpan Span, FMarker& Value) const
	{
		Value.Site = &Node;
		const FWords W(Doc, Span);
		if (W.Num() == 1 && Interval(W[0], Value.Ms, true)) { return true; }
		if (W.Symbol(0, TEXT("@")) && W.Id(1))
		{
			Value.Base = W[1].Text;
			if (W.Num() == 2) { return true; }
			if (W.Num() == 4 && (W.Symbol(2, TEXT("+")) || W.Symbol(2, TEXT("-"))) && Interval(W[3], Value.Ms))
			{
				if (W.Symbol(2, TEXT("-"))) { Value.Ms = -Value.Ms; }
				return true;
			}
		}
		return Fail(Issues, Doc, Node, TEXT("DSK3101"),
			FString::Printf(TEXT("Invalid time '%s'. Frame expressions require a positive FrameRate."), *Doc.Slice(Span)));
	}

	// Resolve forward references without recursion. A marker's offset stays fractional until the final clip.
	bool FClock::Resolve(FMarker& Marker)
	{
		TArray<FMarker*, TInlineAllocator<8>> Chain;
		FMarker* Current = &Marker;
		while (!Current->Base.IsEmpty())
		{
			if (Current->bResolving)
			{
				return Fail(Issues, Doc, *Current->Site, TEXT("DSK3101"), TEXT("Cyclic marker reference through @") + Current->Base);
			}
			Current->bResolving = true;
			Chain.Add(Current);
			FMarker* Base = Markers.Find(Current->Base);
			if (!Base)
			{
				return Fail(Issues, Doc, *Current->Site, TEXT("DSK3101"), TEXT("Unknown marker @") + Current->Base);
			}
			Current = Base;
		}
		double Time = Current->Ms;
		while (!Chain.IsEmpty())
		{
			Current = Chain.Pop();
			Time += Current->Ms;
			Current->Ms = Time;
			Current->Base.Reset();
			Current->bResolving = false;
		}
		return true;
	}

	bool FClock::Endpoint(const FNode& Node, FSpan Span, int32& OutMs) const
	{
		FMarker Value;
		if (!Read(Node, Span, Value)) { return false; }
		if (!Value.Base.IsEmpty())
		{
			const FMarker* Base = Markers.Find(Value.Base);
			if (!Base) { return Fail(Issues, Doc, Node, TEXT("DSK3101"), TEXT("Unknown marker @") + Value.Base); }
			Value.Ms += Base->Ms;
		}
		if (Value.Ms < -UE_DOUBLE_SMALL_NUMBER || Value.Ms > Duration + UE_DOUBLE_SMALL_NUMBER)
		{
			return Fail(Issues, Doc, Node, TEXT("DSK3101"), TEXT("Time outside action duration: ") + Doc.Slice(Span));
		}
		OutMs = int32(FMath::RoundToInt64(Value.Ms));
		return true;
	}

	bool FClock::Initialize(const FNode& Action, FDreamSkillAction& Result)
	{
		const FNode* Length = nullptr;
		const FNode* Definitions = nullptr;
		const FNode* ViewGroup = nullptr;
		const FNode* SpaceGroup = nullptr;
		const FNode* EffectsGroup = nullptr;
		const FNode* TracksGroup = nullptr;
		const FNode* Rig = nullptr;
		const FNode* Stage = nullptr;
		const FNode* PairGroup = nullptr;
		for (int32 Index : Action.Children)
		{
			const FNode& Node = Doc.Nodes[Index];
			if (Node.Kind == ENodeKind::Timeline) { Tracks = &Node; }
			else if (Node.Kind == ENodeKind::Group && Node.Name == TEXT("View")) { ViewGroup = &Node; }
			else if (Node.Kind == ENodeKind::Group && Node.Name == TEXT("Space")) { SpaceGroup = &Node; }
			else if (Node.Kind == ENodeKind::Group && Node.Name == TEXT("Effects")) { EffectsGroup = &Node; }
			else if (Node.Kind == ENodeKind::Group && Node.Name == TEXT("Tracks")) { TracksGroup = &Node; }
			else if (Node.Kind == ENodeKind::Group && Node.Name == TEXT("CameraRig")) { Rig = &Node; }
			else if (Node.Kind == ENodeKind::Field && Node.Name == TEXT("Stage")) { Stage = &Node; }
			else if (Node.Kind == ENodeKind::Group && Node.Name == TEXT("Interaction")) { PairGroup = &Node; }
			else if (Node.Kind == ENodeKind::Group && Node.Name == TEXT("Markers")) { Definitions = &Node; }
			else if (Node.Kind == ENodeKind::Field && Node.Name == TEXT("Duration")) { Length = &Node; }
			else if (Node.Kind == ENodeKind::Field && Node.Name == TEXT("Instant"))
			{
				const FWords W(Doc, Node.ValueSpan);
				if (W.Num() != 1 || (!W.Word(0, TEXT("true")) && !W.Word(0, TEXT("false"))))
				{
					return Fail(Issues, Doc, Node, TEXT("DSK3105"), TEXT("Instant requires true or false."));
				}
				Result.bInstant = W.Word(0, TEXT("true"));
			}
			else if (Node.Kind == ENodeKind::Field && Node.Name == TEXT("FrameRate"))
			{
				const FWords W(Doc, Node.ValueSpan);
				if (W.Num() != 1 || !W[0].Is(ETokenKind::Number) || !W[0].Unit.IsEmpty()
					|| W[0].Number < 1 || W[0].Number > MAX_int32 || double(int32(W[0].Number)) != W[0].Number)
				{
					return Fail(Issues, Doc, Node, TEXT("DSK3105"), TEXT("FrameRate requires a positive integer."));
				}
				Rate = int32(W[0].Number);
			}
		}

		if (SpaceGroup && !ViewGroup)
		{
			return Fail(Issues, Doc, *SpaceGroup, TEXT("DSK4105"), TEXT("Space requires a View block."));
		}
		if (Rig && (!ViewGroup || Stage))
		{
			return Fail(Issues, Doc, *Rig, TEXT("DSK4104"), Stage ? TEXT("CameraRig conflicts with Stage.") : TEXT("CameraRig requires View."));
		}
		if (ViewGroup && (Result.bInstant || PairGroup))
		{
			return Fail(Issues, Doc, *ViewGroup, TEXT("DSK4103"), TEXT("View conflicts with Instant or Interaction."));
		}
		if (Result.bInstant && TracksGroup)
		{
			return Fail(Issues, Doc, *TracksGroup, TEXT("DSK4107"), TEXT("Instant actions cannot contain Tracks."));
		}
		if (Result.bInstant ? (Length || Tracks) : !Length)
		{
			return Fail(Issues, Doc, Action, TEXT("DSK3105"), TEXT("Specify Duration or Instant = true. Instant actions cannot have a timeline."));
		}
		if (Length)
		{
			const FWords W(Doc, Length->ValueSpan);
			if (W.Num() != 1 || !Interval(W[0], Duration) || Duration < 0.5)
			{
				return Fail(Issues, Doc, *Length, TEXT("DSK3105"), TEXT("Duration must resolve to positive milliseconds. Frames require FrameRate."));
			}
			Result.DurationMs = int32(FMath::RoundToInt64(Duration));
		}

		Markers.Add(TEXT("Start"), FMarker{});
		Markers.Add(TEXT("End"), FMarker{ nullptr, {}, Duration });
		if (Definitions)
		{
			for (int32 Index : Definitions->Children)
			{
				const FNode& Node = Doc.Nodes[Index];
				if (Node.Kind != ENodeKind::Field || Markers.Contains(Node.Name))
				{
					return Fail(Issues, Doc, Node, TEXT("DSK3101"), TEXT("Invalid or reserved marker: ") + Node.Name);
				}
				if (!Read(Node, Node.ValueSpan, Markers.Add(Node.Name))) { return false; }
			}
			// Validate unused definitions too. Source order makes the first error deterministic.
			for (int32 Index : Definitions->Children)
			{
				const FNode& Node = Doc.Nodes[Index];
				FMarker& Marker = Markers.FindChecked(Node.Name);
				if (!Resolve(Marker)) { return false; }
				if (Node.Name.Len() >= NAME_SIZE || Node.Name.Equals(TEXT("None"), ESearchCase::IgnoreCase)
					|| Result.Markers.Contains(FName(*Node.Name)))
				{
					return Fail(Issues, Doc, Node, TEXT("DSK3101"), TEXT("Invalid or repeated marker name: ") + Node.Name);
				}
				if (Marker.Ms < -UE_DOUBLE_SMALL_NUMBER || Marker.Ms > Duration + UE_DOUBLE_SMALL_NUMBER)
				{
					return Fail(Issues, Doc, Node, TEXT("DSK3101"), TEXT("Marker outside action duration: ") + Node.Name);
				}
				Result.Markers.Add(FName(*Node.Name), int32(FMath::RoundToInt64(Marker.Ms)));
			}
		}
		if (ViewGroup && !ReadView(*ViewGroup, Result)) { return false; }
		if (SpaceGroup && !ReadSpace(*SpaceGroup, Result)) { return false; }
		if (EffectsGroup && !ReadEffects(*EffectsGroup, Result)) { return false; }
		if (TracksGroup && !ReadTracks(*TracksGroup, Result)) { return false; }
		return !Rig || ReadRig(*Rig, Result);
	}
}
