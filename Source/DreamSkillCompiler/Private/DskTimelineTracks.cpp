// Copyright DreamMoon. All Rights Reserved.

#include "DskTimelineClock.h"

#include "DreamSkillTrackRegistry.h"

namespace UE::DreamSkill::Compiler::Timeline
{
	bool FClock::ReadTracks(const FNode& Group, FDreamSkillAction& Result) const
	{
		auto Reject = [&](const FNode& Node, const FString& Reason)
		{
			return Fail(Issues, Doc, Node, TEXT("DSK4107"), Reason);
		};
		if (Group.Children.IsEmpty()) { return Reject(Group, TEXT("Expected a named track block.")); }
		if (!IsInGameThread()) { return Reject(Group, TEXT("Compile registered Tracks on the game thread.")); }
		TSet<FName> Ids;
		for (int32 Index : Group.Children)
		{
			const FNode& Node = Doc.Nodes[Index];
			if (Node.Kind != ENodeKind::Group || Node.Name.Len() >= NAME_SIZE) { return Reject(Node, TEXT("Expected a named track block.")); }
			FDreamSkillTrack Track;
			Track.Id = FName(*Node.Name);
			if (Track.Id.IsNone() || Ids.Contains(Track.Id)) { return Reject(Node, TEXT("Invalid or repeated track ID: ") + Node.Name); }
			Ids.Add(Track.Id);

			// Fields can precede Type and Version. Preserve quoted strings and units for the registered schema.
			TMap<FName, const FNode*> Sites;
			TMap<FName, FString> Raw;
			for (int32 Child : Node.Children)
			{
				const FNode& Field = Doc.Nodes[Child];
				if (Field.Kind != ENodeKind::Field || Field.Name.Len() >= NAME_SIZE) { return Reject(Field, TEXT("Expected a track field.")); }
				const FName Key(*Field.Name);
				if (Key.IsNone() || Sites.Contains(Key)) { return Reject(Field, TEXT("Invalid or repeated track field: ") + Field.Name); }
				Sites.Add(Key, &Field);
				if (Key != TEXT("Type") && Key != TEXT("Version") && Key != TEXT("Start") && Key != TEXT("End"))
				{
					Raw.Add(Key, Doc.Slice(Field.ValueSpan));
				}
			}
			for (const TCHAR* Key : { TEXT("Type"), TEXT("Version"), TEXT("Start"), TEXT("End") })
			{
				if (!Sites.Contains(FName(Key))) { return Reject(Node, TEXT("Missing Tracks.") + Node.Name + TEXT(".") + Key); }
			}
			const FNode& Type = *Sites.FindChecked(TEXT("Type"));
			const FNode& Version = *Sites.FindChecked(TEXT("Version"));
			const FWords T(Doc, Type.ValueSpan);
			const FWords V(Doc, Version.ValueSpan);
			if (T.Num() != 1 || !T.Id(0) || T[0].Text.Len() >= NAME_SIZE || T[0].Text == TEXT("None"))
			{
				return Reject(Type, TEXT("Expected a track type identifier."));
			}
			if (V.Num() != 1 || !V[0].Is(ETokenKind::Number) || !V[0].Unit.IsEmpty() || !FMath::IsFinite(V[0].Number)
				|| V[0].Number < 1 || V[0].Number > MAX_int32 || V[0].Number != FMath::FloorToDouble(V[0].Number))
			{
				return Reject(Version, TEXT("Expected a positive integer track version."));
			}
			Track.Type = FName(*T[0].Text);
			Track.Version = int32(V[0].Number);
			FDreamSkillTrackSchema Schema;
			if (!FDreamSkillTrackRegistry::Find(Track.Type, Track.Version, Schema))
			{
				const bool bKnown = FDreamSkillTrackRegistry::List().ContainsByPredicate(
					[&Track](const FDreamSkillTrackSchema& Entry) { return Entry.Type == Track.Type; });
				if (!bKnown) { return Reject(Type, TEXT("Unregistered track type: ") + T[0].Text); }
				return Reject(Version, FString::Printf(TEXT("Unsupported %s track version %d."), *T[0].Text, Track.Version));
			}
			const FNode& Start = *Sites.FindChecked(TEXT("Start"));
			const FNode& End = *Sites.FindChecked(TEXT("End"));
			if (!Endpoint(Start, Start.ValueSpan, Track.StartMs) || !Endpoint(End, End.ValueSpan, Track.EndMs)) { return false; }
			if (Track.EndMs <= Track.StartMs) { return Reject(End, TEXT("Track End must be later than Start.")); }

			FString Error;
			FName Invalid;
			if (!Schema.Compile(Track, Raw, Error, Invalid))
			{
				const FNode* Site = Sites.FindRef(Invalid);
				return Reject(Site ? *Site : Node, TEXT("Tracks.") + Node.Name + TEXT(": ") + Error);
			}
			Result.Tracks.Add(MoveTemp(Track));
		}
		return true;
	}
}
