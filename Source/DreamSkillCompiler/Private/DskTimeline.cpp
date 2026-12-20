// Copyright DreamMoon. All Rights Reserved.

#include "DskTimeline.h"

#include "DskTimelineClock.h"

namespace UE::DreamSkill::Compiler::Timeline
{
	enum class ESpan : uint8 { Point, Range, Either };

	struct FTrack
	{
		const TCHAR* Name;
		TArray<const TCHAR*> Verbs;
		ESpan Form;
		bool bPresentation = false;
	};

	static const FTrack* FindTrack(const FString& Name)
	{
		static const FTrack Rules[] = {
			{ TEXT("anim"), { TEXT("play") }, ESpan::Either },
			{ TEXT("motion"), { TEXT("warp"), TEXT("rms") }, ESpan::Range },
			{ TEXT("hit"), { TEXT("detect") }, ESpan::Either },
			{ TEXT("projectile"), { TEXT("spawn") }, ESpan::Point },
			{ TEXT("combo"), { TEXT("window") }, ESpan::Range },
			{ TEXT("cancel"), { TEXT("window") }, ESpan::Range },
			{ TEXT("defense"), { TEXT("immune"), TEXT("perfect") }, ESpan::Range },
			{ TEXT("control"), { TEXT("block"), TEXT("moveScale") }, ESpan::Range },
			{ TEXT("event"), { TEXT("apply") }, ESpan::Point },
			// Keep presentation arguments intact for the stage compiler.
			{ TEXT("camera"), { TEXT("shake"), TEXT("blend"), TEXT("cut"), TEXT("whip"), TEXT("push") }, ESpan::Either, true },
			{ TEXT("light"), { TEXT("ramp"), TEXT("restore"), TEXT("key") }, ESpan::Either, true },
			{ TEXT("mask"), { TEXT("distort"), TEXT("exposure"), TEXT("streaks"), TEXT("comic"), TEXT("cut"), TEXT("fade") }, ESpan::Either, true },
			{ TEXT("vfx"), { TEXT("spawn"), TEXT("stop") }, ESpan::Either, true },
			{ TEXT("audio"), { TEXT("sound"), TEXT("music") }, ESpan::Either, true },
			{ TEXT("ui"), { TEXT("hide"), TEXT("show"), TEXT("text"), TEXT("clear") }, ESpan::Either, true },
			{ TEXT("sequence"), { TEXT("play") }, ESpan::Either, true },
			{ TEXT("blocking"), { TEXT("move"), TEXT("face"), TEXT("look"), TEXT("back") }, ESpan::Either, true }
		};
		for (const FTrack& Rule : Rules)
		{
			if (Name.Equals(Rule.Name, ESearchCase::CaseSensitive)) { return &Rule; }
		}
		return nullptr;
	}

	static int32 ReferenceEnd(const FWords& W, int32 Start)
	{
		if (!W.Id(Start)) { return INDEX_NONE; }
		int32 I = Start + 1;
		while (W.Symbol(I, TEXT(".")) && W.Id(I + 1)) { I += 2; }
		return I;
	}

	static bool ReadLayer(const FWords& W, FName& Channel, bool& bMaster)
	{
		int32 I = ReferenceEnd(W, 0);
		if (W.Word(0, TEXT("Montage")) && W.Symbol(1, TEXT("(")) && W.Symbol(3, TEXT(")")) && W[2].Is(ETokenKind::String))
		{
			I = 4;
		}
		if (W.Word(I, TEXT("section")) && W.Id(I + 1)) { I += 2; }
		if (!W.Word(I, TEXT("on")) || !W.Id(I + 1)) { return false; }
		Channel = FName(*W[I + 1].Text);
		bool bSync = false, bLoop = false, bAdditive = false;
		for (I += 2; I < W.Num(); ++I)
		{
			if (W.Word(I, TEXT("master")) && !bMaster && !bSync) { bMaster = true; }
			else if (W.Word(I, TEXT("loop")) && !bLoop) { bLoop = true; }
			else if (W.Word(I, TEXT("additive")) && !bAdditive) { bAdditive = true; }
			else if (W.Word(I, TEXT("sync")) && !bMaster && !bSync && (W.Word(I + 1, TEXT("Independent")) || W.Word(I + 1, TEXT("Normalized"))))
			{
				bSync = true;
				++I;
			}
			else { return false; }
		}
		return !Channel.IsNone();
	}

	struct FBuilder
	{
		const FClock& Clock;
		FDreamSkillAction& Action;
		bool bHasMaster = false;
		TMultiMap<FName, FIntPoint> Layers;

		bool Add(const FTrack& Rule, const FNode& Node)
		{
			const auto Error = [&](const TCHAR* Code, const FString& Reason)
			{
				return Fail(Clock.Issues, Clock.Doc, Node, Code, Reason);
			};
			if (!Rule.Verbs.ContainsByPredicate([&Node](const TCHAR* Verb) { return Node.Name.Equals(Verb, ESearchCase::CaseSensitive); }))
			{
				return Error(TEXT("DSK3103"), FString::Printf(TEXT("Unknown %s verb '%s'."), Rule.Name, *Node.Name));
			}
			const bool bRange = Node.EndTime.Length > 0;
			if ((Rule.Form == ESpan::Point && bRange) || (Rule.Form == ESpan::Range && !bRange))
			{
				return Error(TEXT("DSK3104"), bRange ? TEXT("Expected a point event.") : TEXT("Expected a time range."));
			}

			FDreamSkillClip& Clip = Action.Clips.AddDefaulted_GetRef();
			Clip.Track = FName(Rule.Name);
			Clip.Verb = FName(*Node.Name);
			Clip.Arguments = Clock.Doc.Slice(Node.ValueSpan);
			Clip.bPresentation = Rule.bPresentation;
			if (!Clock.Endpoint(Node, Node.StartTime, Clip.StartMs)
				|| (bRange && !Clock.Endpoint(Node, Node.EndTime, Clip.EndMs))) { return false; }
			if (bRange && Clip.EndMs <= Clip.StartMs)
			{
				return Error(TEXT("DSK3101"), TEXT("Range end must be later than its start at millisecond resolution."));
			}
			if (Clip.bPresentation)
			{
				if (Action.CameraRig.bEnabled && Clip.Track == TEXT("camera"))
				{
					return Error(TEXT("DSK4104"), TEXT("CameraRig conflicts with a timeline camera track."));
				}
				if (Action.View.bEnabled && (Clip.Track != TEXT("camera") || Clip.Verb == TEXT("shake")))
				{
					return Error(TEXT("DSK4103"), TEXT("View supports camera poses only. Conflicting track: ") + Clip.Track.ToString());
				}
				return true;
			}

			const FWords W(Clock.Doc, Node.ValueSpan);
			const auto BadArgs = [&]() { return Error(TEXT("DSK3104"), TEXT("Invalid arguments for ") + Node.Name + TEXT(": ") + Clip.Arguments); };
			if (Clip.Track == TEXT("anim"))
			{
				FName& Channel = Clip.Channel;
				bool bMaster = false;
				if (!ReadLayer(W, Channel, bMaster)) { return BadArgs(); }
				if (bMaster && bHasMaster) { return Error(TEXT("DSK3102"), TEXT("Only one master animation is allowed.")); }
				bHasMaster |= bMaster;
				const FIntPoint Range(Clip.StartMs, bRange ? Clip.EndMs : Action.DurationMs);
				for (auto It = Layers.CreateConstKeyIterator(Channel); It; ++It)
				{
					if (Range.X < It.Value().Y && Range.Y > It.Value().X)
					{
						return Error(TEXT("DSK3102"), TEXT("Overlapping animations on channel ") + Channel.ToString());
					}
				}
				Layers.Add(Channel, Range);
			}
			else if (Clip.Verb == TEXT("window"))
			{
				if (W.Num() != 1 || !W.Id(0)) { return BadArgs(); }
				const FName Id(*W[0].Text);
				if (Id.IsNone() || Action.FindWindow(Id)) { return Error(TEXT("DSK3104"), TEXT("Invalid or duplicate window: ") + W[0].Text); }
				FDreamSkillWindow& Window = Action.Windows.AddDefaulted_GetRef();
				Window.Id = Id;
				Window.Kind = Clip.Track;
				Window.StartMs = Clip.StartMs;
				Window.EndMs = Clip.EndMs;
			}
			else if (Clip.Track == TEXT("hit"))
			{
				if (!W.Id(0)) { return BadArgs(); }
				FDreamSkillHitEvent& Event = Action.HitEvents.AddDefaulted_GetRef();
				Event.Hit = FName(*W[0].Text);
				Event.StartMs = Clip.StartMs;
				Event.EndMs = Clip.EndMs;
				if (W.Num() != 1)
				{
					double Every = 0;
					if (!bRange || W.Num() != 3 || !W.Word(1, TEXT("every")) || !Clock.Interval(W[2], Every) || Every < 0.5) { return BadArgs(); }
					Event.EveryMs = int32(FMath::RoundToInt64(Every));
				}
			}
			else if (Clip.Track == TEXT("motion"))
			{
				const bool bWarp = Clip.Verb == TEXT("warp");
				if (!W.Id(0) || !W.Word(1, bWarp ? TEXT("stop") : TEXT("distance"))
					|| !(W.Num() == 3 || (!bWarp && W.Num() == 5 && W.Word(3, TEXT("curve")) && W.Id(4)))
					|| !W[2].Is(ETokenKind::Number) || W[2].Unit != TEXT("cm") || W[2].Number > MAX_flt) { return BadArgs(); }
				for (const FDreamSkillMotion& Other : Action.Motions)
				{
					if (Clip.StartMs < Other.EndMs && Clip.EndMs > Other.StartMs)
					{
						return Error(TEXT("DSK3102"), TEXT("Overlapping motion requests control the same axes."));
					}
				}
				FDreamSkillMotion& Motion = Action.Motions.AddDefaulted_GetRef();
				Motion.StartMs = Clip.StartMs;
				Motion.EndMs = Clip.EndMs;
				Motion.Target = FName(*W[0].Text);
				Motion.Source = bWarp ? EDreamSkillMotionSource::Warp : EDreamSkillMotionSource::RootMotionSource;
				if (bWarp) { Motion.StopDistanceCm = float(W[2].Number); }
				else { Motion.DistanceCm = float(W[2].Number); }
				if (W.Num() == 5) { Motion.Curve = FName(*W[4].Text); }
			}
			else if (Clip.Track == TEXT("projectile"))
			{
				if (W.Num() != 5 || !W.Id(0) || !W.Word(1, TEXT("at")) || !W.Id(2) || !W.Word(3, TEXT("toward")) || !W.Id(4)) { return BadArgs(); }
			}
			else if (Clip.Track == TEXT("event"))
			{
				if (!W.Id(0) || !W.Word(1, TEXT("to")) || !W.Id(2) || !W.Word(3, TEXT("then"))
					|| !W.Word(4, TEXT("emit")) || ReferenceEnd(W, 5) != W.Num()) { return BadArgs(); }
			}
			else if (Clip.Verb == TEXT("moveScale"))
			{
				if (W.Num() != 1 || !W[0].Is(ETokenKind::Number) || !W[0].Unit.IsEmpty()) { return BadArgs(); }
			}
			else
			{
				const int32 End = ReferenceEnd(W, 0);
				if (Clip.Verb == TEXT("perfect"))
				{
					if (End + 2 != W.Num() || !W.Word(End, TEXT("grant")) || !W.Id(End + 1)) { return BadArgs(); }
				}
				else if (End != W.Num()) { return BadArgs(); }
			}
			return true;
		}
	};
}

namespace UE::DreamSkill::Compiler
{
	bool LowerTimeline(const Lang::FDocument& Doc, int32 ActionIndex, int32 FrameRate,
		FDreamSkillAction& Out, TArray<FIssue>& Issues)
	{
		if (!Doc.Nodes.IsValidIndex(ActionIndex) || Doc.Nodes[ActionIndex].Kind != Lang::ENodeKind::Action)
		{
			return Fail(Issues, Doc, Lang::FNode{}, TEXT("DSK3105"), TEXT("Expected an expanded action."));
		}
		FDreamSkillAction Result;
		Timeline::FClock Clock(Doc, Issues, FrameRate);
		if (!Clock.Initialize(Doc.Nodes[ActionIndex], Result)) { return false; }
		if (Clock.Tracks)
		{
			Timeline::FBuilder Builder{ Clock, Result, false, {} };
			for (int32 TrackIndex : Clock.Tracks->Children)
			{
				const Lang::FNode& Track = Doc.Nodes[TrackIndex];
				const Timeline::FTrack* Rule = Timeline::FindTrack(Track.Name);
				if (!Rule || Track.Kind != Lang::ENodeKind::Track)
				{
					return Fail(Issues, Doc, Track, TEXT("DSK3103"), TEXT("Unknown or unexpanded track: ") + Track.Name);
				}
				for (int32 Event : Track.Children)
				{
					if (!Builder.Add(*Rule, Doc.Nodes[Event])) { return false; }
				}
			}
		}
		Out.DurationMs = Result.DurationMs;
		Out.bInstant = Result.bInstant;
		Out.Markers = MoveTemp(Result.Markers);
		Out.View = Result.View;
		Out.Space = Result.Space;
		Out.Effects = MoveTemp(Result.Effects);
		Out.Tracks = MoveTemp(Result.Tracks);
		Out.CameraRig = MoveTemp(Result.CameraRig);
		Out.Windows = MoveTemp(Result.Windows);
		Out.HitEvents = MoveTemp(Result.HitEvents);
		Out.Motions = MoveTemp(Result.Motions);
		Out.Clips = MoveTemp(Result.Clips);
		return true;
	}
}
