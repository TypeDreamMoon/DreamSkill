// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillClocks.h"
#include "Algo/BinarySearch.h"
#include "DreamSkillExecution.h"

int64 FDreamSkillClockSample::TimeUs(EDreamSkillClock Domain) const
{
	return Domain <= EDreamSkillClock::Root ? Values[int32(Domain)] : INDEX_NONE;
}

int64 FDreamSkillClockSample::TimeMs(EDreamSkillClock Domain) const
{
	const int64 Us = TimeUs(Domain);
	return Us < 0 ? INDEX_NONE : Us / 1000;
}

bool FDreamSkillClockSample::Crossed(const FDreamSkillClockSample& Previous, EDreamSkillClock Domain, int64 AtUs) const
{
	return AtUs >= 0 && Previous.TimeUs(Domain) < AtUs && AtUs <= TimeUs(Domain);
}

FDreamSkillClocks::FDreamSkillClocks()
{
	Current.Links[int32(EDreamSkillClock::Action)].Parent = EDreamSkillClock::Combat;
}

void FDreamSkillClocks::Reset()
{
	*this = FDreamSkillClocks();
}

EDreamSkillClock FDreamSkillClocks::Source(EDreamSkillClock Domain) const
{
	return Domain < EDreamSkillClock::Root ? Current.Links[int32(Domain)].Parent : EDreamSkillClock::Root;
}

int32 FDreamSkillClocks::RatePermille(EDreamSkillClock Domain) const
{
	return Domain < EDreamSkillClock::Root ? Current.Links[int32(Domain)].Rate : Domain == EDreamSkillClock::Root ? 1000 : 0;
}

bool FDreamSkillClocks::IsPaused(EDreamSkillClock Domain) const
{
	return Domain < EDreamSkillClock::Root && Current.Links[int32(Domain)].bPaused;
}

bool FDreamSkillClocks::Map(EDreamSkillClock Domain, EDreamSkillClock Parent, int32 Rate, FString& Error)
{
	using EClock = EDreamSkillClock;
	Error.Reset();
	if (Domain >= EClock::Root || Parent > EClock::Root || Rate <= 0)
	{
		Error = TEXT("Expected a local domain, a valid source and a positive rate in thousandths.");
		return false;
	}
	if (Mode == EDreamSkillClockDriver::ExternalAction && Domain == EClock::Action)
	{
		Error = TEXT("The external action driver already owns this clock.");
		return false;
	}
	for (EClock Cursor = Parent; Cursor != EClock::Root; Cursor = Source(Cursor))
	{
		if (Cursor == Domain)
		{
			Error = TEXT("A clock cannot depend on itself, even through another paused clock.");
			return false;
		}
		if (Active && Domain <= EClock::Input && Cursor > EClock::Input)
		{
			Error = TEXT("Presentation and replay clocks cannot drive authoritative gameplay.");
			return false;
		}
	}
	auto& Link = Current.Links[int32(Domain)];
	if (Link.Parent == Parent && Link.Rate == Rate) { return true; }
	Split();
	Link.Parent = Parent;
	Link.Rate = Rate;
	return true;
}

bool FDreamSkillClocks::Pause(EDreamSkillClock Domain, bool bPaused)
{
	if (Domain >= EDreamSkillClock::Root ||
		(Mode == EDreamSkillClockDriver::ExternalAction && Domain == EDreamSkillClock::Action)) { return false; }
	auto& Link = Current.Links[int32(Domain)];
	if (Link.bPaused != bPaused)
	{
		Split();
		Link.bPaused = bPaused;
	}
	return true;
}

// Resolve each edge once from its segment origin, not once per frame. Carry sub-microsecond
// rate remainders across edits. Quotient/remainder arithmetic avoids multiplying a full int64 time.
bool FDreamSkillClocks::Evaluate(const FSegment& Segment, int64 RootUs, FDreamSkillClockSample& Result, int32* Remainder)
{
	const auto& Base = Segment.Base.Values;
	if (RootUs < Base[Count]) { return false; }
	bool Ready[Count + 1] = {};
	Ready[Count] = true;
	Result.Values[Count] = RootUs;
	int32 Left = Count;
	while (Left)
	{
		const int32 Before = Left;
		for (int32 I = 0; I < Count; ++I)
		{
			const auto& Link = Segment.Links[I];
			const int32 Parent = int32(Link.Parent);
			if (Ready[I] || !Ready[Parent]) { continue; }
			const int64 Delta = Link.bPaused ? 0 : Result.Values[Parent] - Base[Parent];
			const int64 Fraction = (Delta % 1000) * Link.Rate + Segment.Remainder[I];
			const int64 Extra = Fraction / 1000;
			const int64 Room = MAX_int64 - Base[I];
			if (Extra > Room || Delta / 1000 > (Room - Extra) / Link.Rate) { return false; }
			Result.Values[I] = Base[I] + (Delta / 1000) * Link.Rate + Extra;
			if (Remainder) { Remainder[I] = int32(Fraction % 1000); }
			Ready[I] = true;
			--Left;
		}
		if (Before == Left) { return false; }
	}
	return true;
}

void FDreamSkillClocks::Split()
{
	const int64 At = TimeUs(EDreamSkillClock::Root);
	if (Current.Base.TimeUs(EDreamSkillClock::Root) == At) { return; }
	const auto& Previous = History.Add_GetRef(Current);
	// This instant was checked by the last successful advance.
	verify(Evaluate(Previous, At, Current.Base, Current.Remainder));
}

bool FDreamSkillClocks::SampleAt(int64 RootUs, FDreamSkillClockSample& Out, FString& Error) const
{
	Error.Reset();
	if (RootUs < 0) { Error = TEXT("Root time cannot be negative."); return false; }
	const FSegment* Segment = &Current;
	if (RootUs < Current.Base.TimeUs(EDreamSkillClock::Root))
	{
		const int32 Index = Algo::UpperBoundBy(History, RootUs,
			[](const FSegment& Item) { return Item.Base.TimeUs(EDreamSkillClock::Root); }) - 1;
		if (!History.IsValidIndex(Index)) { Error = TEXT("No mapping history for this sample."); return false; }
		Segment = &History[Index];
	}
	FDreamSkillClockSample Sample;
	if (!Evaluate(*Segment, RootUs, Sample))
	{
		Error = TEXT("Time mapping exceeds the signed microsecond range.");
		return false;
	}
	Out = Sample;
	return true;
}

bool FDreamSkillClocks::AdvanceTo(int64 RootUs, FString& Error)
{
	if (Active) { Error = TEXT("Use the bound authority driver to advance this execution."); return false; }
	if (RootUs < TimeUs(EDreamSkillClock::Root)) { Error = TEXT("Use SampleAt for reverse playback."); return false; }
	return SampleAt(RootUs, Now, Error);
}

bool FDreamSkillClocks::BeginAuthority(const FDreamSkillActionHandle& Handle, TConstArrayView<FDreamSkillClockEvent> Events,
	FString& Error, EDreamSkillClockDriver Driver)
{
	Error.Reset();
	if (!Handle.Owner.IsValid() || !Handle.ExecutionId.IsValid() || !Handle.Generation || Handle.ActionId.IsNone() || Handle.Version <= 0
		|| (Driver != EDreamSkillClockDriver::Root && Driver != EDreamSkillClockDriver::ExternalAction))
	{
		Error = TEXT("Expected a valid action handle and a single authority driver.");
		return false;
	}
	if (Active && (Active->ExecutionId != Handle.ExecutionId || Active->Owner != Handle.Owner ||
		Active->Version != Handle.Version || Handle.Generation <= Active->Generation))
	{
		Error = TEXT("Only a newer generation of this execution can replace its active timeline.");
		return false;
	}
	TMap<FName, FDreamSkillClockEvent> Unique;
	for (const auto& Event : Events)
	{
		if (Event.Id.IsNone() || Event.AtUs < 0 || Event.Domain > EDreamSkillClock::Input)
		{
			Error = TEXT("Authority events require an ID, a nonnegative time and a gameplay domain.");
			return false;
		}
		if (const auto* Earlier = Unique.Find(Event.Id))
		{
			if (Earlier->AtUs != Event.AtUs || Earlier->Domain != Event.Domain)
			{
				Error = TEXT("Conflicting schedules for event ") + Event.Id.ToString();
				return false;
			}
			continue;
		}
		Unique.Add(Event.Id, Event);
	}
	Reset();
	Active = MakeShared<FDreamSkillActionHandle>(Handle);
	Mode = Driver;
	if (Mode == EDreamSkillClockDriver::ExternalAction)
	{
		Current.Links[int32(EDreamSkillClock::Action)].Parent = EDreamSkillClock::Root;
	}
	for (const auto& Pair : Unique) { Queue[int32(Pair.Value.Domain)].Add(Pair.Value); }
	for (auto& List : Queue)
	{
		List.Sort([](const auto& A, const auto& B) { return A.AtUs < B.AtUs; });
	}
	return true;
}

bool FDreamSkillClocks::AdvanceAuthority(const FDreamSkillActionHandle& Expected, int64 RootUs,
	TArray<FDreamSkillClockEvent>& Out, FString& Error)
{
	return Advance(Expected, EDreamSkillClockDriver::Root, RootUs, Out, Error);
}

bool FDreamSkillClocks::AdvanceActionMs(const FDreamSkillActionHandle& Expected, int32 ActionMs,
	TArray<FDreamSkillClockEvent>& Out, FString& Error)
{
	return Advance(Expected, EDreamSkillClockDriver::ExternalAction, int64(ActionMs) * 1000, Out, Error);
}

bool FDreamSkillClocks::Advance(const FDreamSkillActionHandle& Expected, EDreamSkillClockDriver Driver, int64 RootUs,
	TArray<FDreamSkillClockEvent>& Out, FString& Error)
{
	Out.Reset();
	if (!Active || *Active != Expected || Mode != Driver)
	{
		Error = TEXT("Stale action handle or incorrect time driver.");
		return false;
	}
	const int64 Previous = TimeUs(EDreamSkillClock::Root);
	if (RootUs < Previous) { Error = TEXT("Reverse samples cannot advance authority."); return false; }
	FDreamSkillClockSample Target;
	if (!SampleAt(RootUs, Target, Error)) { return false; }
	struct FCrossing
	{
		int64 Root;
		const FDreamSkillClockEvent* Event;
	};
	TArray<FCrossing, TInlineAllocator<8>> Due;
	for (int32 I = 0; I < Count; ++I)
	{
		const auto& List = Queue[I];
		while (Next[I] < List.Num() && List[Next[I]].AtUs <= Target.Values[I])
		{
			const auto& Event = List[Next[I]++];
			// Invert the monotonic mapping at integer resolution. A long frame must order
			// different domains exactly as one-microsecond steps would, including quantized ties.
			int64 Lo = Previous, Hi = RootUs;
			while (Lo < Hi)
			{
				const int64 Mid = Lo + (Hi - Lo) / 2;
				FDreamSkillClockSample Point;
				verify(Evaluate(Current, Mid, Point));
				if (Point.Values[I] >= Event.AtUs) { Hi = Mid; }
				else { Lo = Mid + 1; }
			}
			Due.Add({Lo, &Event});
		}
	}
	Due.Sort([](const FCrossing& A, const FCrossing& B)
	{
		return A.Root == B.Root ? A.Event->Id.LexicalLess(B.Event->Id) : A.Root < B.Root;
	});
	Now = Target;
	Out.Reserve(Due.Num());
	for (const auto& Item : Due) { Out.Add(*Item.Event); }
	return true;
}
