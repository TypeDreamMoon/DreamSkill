// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSimulation.h"

#include "DreamSkillArbitration.h"
#include "DreamSkillControls.h"
#include "DreamSkillEligibility.h"

namespace UE::DreamSkill::Simulation
{
	static bool ValidWrites(const TMap<FName, float>& Values)
	{
		for (const auto& Pair : Values)
		{
			if (Pair.Key.IsNone() || !FMath::IsFinite(Pair.Value)) { return false; }
		}
		return true;
	}

	static FName ResolveInput(const UDreamSkillSet& Set, FName Trigger)
	{
		FString Name = Trigger.ToString();
		const bool bRelease = Name.RemoveFromEnd(TEXT(".Released"));
		const auto* Mapped = Set.Inputs.Find(FName(*Name));
		if (!Mapped) { return Trigger; }
		return bRelease ? FName(*(Mapped->ToString() + TEXT(".Released"))) : *Mapped;
	}

	struct FRun
	{
		const UDreamSkillSet& Set;
		FDreamSkillInput Input;
		FDreamSkillControls Controls;
		FDreamSkillActionHandle Handle;
		const FDreamSkillAction* Action = nullptr;
		FName State = TEXT("Idle"), Slot;
		int64 Started = 0, Previous = 0;
		int32 Commits = 0, Consumed = 0;
		TSet<FName> Grants;
		TMap<FName, float> Balances;
		TMap<FName, int64> Expiry;
		bool bInjected = false;

		explicit FRun(const UDreamSkillSet& InSet) : Set(InSet) { Input.Reset(Set.InputBufferMs); }

		void Stop(FName Destination)
		{
			Handle = {};
			Action = nullptr;
			Slot = NAME_None;
			State = Destination == TEXT("End") ? FName(TEXT("Idle")) : Destination;
			Grants.Reset();
		}

		FName Attempt(FName Destination, const FDreamSkillSimStep& Step)
		{
			if (Destination == TEXT("End") || Destination == TEXT("Idle") || Destination == TEXT("Hit")
				|| Destination == TEXT("Dead") || Destination == TEXT("Recover"))
			{
				Stop(Destination);
				return NAME_None;
			}

			FString Left, Right;
			if (!Destination.ToString().Split(TEXT("."), &Left, &Right)) { return TEXT("UnsupportedTarget"); }
			const FName NextSlot(*Left);
			const auto* Skill = Set.FindSkill(NextSlot);
			const auto* Next = Skill ? Skill->FindAction(FName(*Right)) : nullptr;
			if (!Next || Skill->bPassive || Next->bInstant) { return TEXT("UnsupportedAction"); }
			const bool bInternal = Slot == NextSlot;
			if (!bInternal)
			{
				// The inert base class supplies no implicit tags. The caller owns the full tag snapshot.
				const FName Problem = FDreamSkillEligibility().Check(*Skill, Step.Context, *GetDefault<UDreamSkillBackend>());
				if (!Problem.IsNone()) { return Problem; }
				if (Expiry.FindRef(Skill->SkillId) > Step.Now) { return TEXT("Cooldown"); }
			}
			for (const auto& Handler : Next->Handlers)
			{
				if (Handler.Event == TEXT("Execute") && !Handler.Calls.IsEmpty()) { return TEXT("UnsupportedExecutor"); }
			}

			TMap<FName, float> Prices = Next->Cost;
			if (!bInternal)
			{
				for (const auto& Pair : Skill->Cost) { Prices.FindOrAdd(Pair.Key) += Pair.Value; }
			}
			auto Affordable = [&]()
			{
				for (const auto& Pair : Prices)
				{
					if (!FMath::IsFinite(Pair.Value) || Pair.Value < 0.f || (Pair.Value > 0.f && Balances.FindRef(Pair.Key) < Pair.Value))
					{
						return false;
					}
				}
				return true;
			};
			if (!Affordable()) { return TEXT("Cost"); }
			if (!bInjected)
			{
				bInjected = true;
				Balances.Append(Step.BeforeCommit);
				if (!Step.Reject.IsNone()) { return Step.Reject; }
				if (!Affordable()) { return TEXT("Cost"); }
			}
			for (const auto& Pair : Prices)
			{
				if (Pair.Value > 0.f) { Balances.FindChecked(Pair.Key) -= Pair.Value; }
			}
			if (!bInternal)
			{
				if (Skill->CooldownMs > 0) { Expiry.Add(Skill->SkillId, Step.Now + Skill->CooldownMs); }
				// Synthetic stable IDs are private to a replay. Compare ordinals across independent runs.
				Handle.Owner = FGuid(0, 0, 0, 1);
				Handle.ExecutionId = FGuid(0, 0, 0, ++Commits);
				Handle.Generation = 0;
			}
			++Handle.Generation;
			Handle.ActionId = Next->Id;
			Handle.Version = Skill->Version;
			Action = Next;
			Slot = NextSlot;
			State = Destination;
			Started = Step.Now;
			Grants.Reset();
			return NAME_None;
		}

		bool Round(const FDreamSkillSimStep& Step, FDreamSkillSimFrame& Row, FString& Error)
		{
			if (Step.Now < Previous || Step.Now > MAX_int64 - MAX_int32 || !ValidWrites(Step.Resources)
				|| !ValidWrites(Step.BeforeCommit))
			{
				Error = TEXT("Expected monotonic nonnegative time and finite, named resource values.");
				return false;
			}
			Row.Now = Step.Now;
			bInjected = false;
			Balances.Append(Step.Resources);
			for (FName Trigger : Step.Commands)
			{
				const uint64 Id = State == TEXT("Dead") ? 0 : Input.Push(ResolveInput(Set, Trigger), Step.Now, Handle);
				if (!Id)
				{
					Error = TEXT("Invalid command or unmatched release: ") + Trigger.ToString();
					return false;
				}
				Row.Submitted.Add(Id);
				Row.Commands.Add(Trigger);
			}
			for (FName Grant : Step.Grants)
			{
				if (!Action || Grant.IsNone() || Grants.Contains(Grant))
				{
					Error = TEXT("Invalid grant: ") + Grant.ToString();
					return false;
				}
				Grants.Add(Grant);
			}

			FDreamSkillArbitration Frame;
			Frame.State = State;
			Frame.Current = Handle;
			Frame.Action = Action;
			Frame.Started = Started;
			Frame.Previous = Previous;
			Frame.Now = Step.Now;
			Frame.Grants = Grants;
			Frame.HasTag = [&](FName Tag) { return Step.Context.Tags.Contains(Tag); };
			Frame.Evaluate = [&](const FString& Guard)
			{
				if (Step.Context.Evaluate) { return Step.Context.Evaluate(Guard); }
				Error = TEXT("Unsupported guard: ") + Guard;
				return false;
			};
			if (Action)
			{
				Frame.LocalMs = int32(FMath::Min<int64>(Step.Now - Started, Action->DurationMs));
				Frame.bCompleted = Frame.LocalMs == Action->DurationMs;
				Frame.ImmuneToStagger = [&](double At)
				{
					for (const auto& Clip : Action->Clips)
					{
						if (Clip.Track == TEXT("defense") && Clip.Verb == TEXT("immune") && Clip.StartMs <= At && At < Clip.EndMs
							&& Clip.Arguments.Replace(TEXT(" "), TEXT("")) == TEXT("Control.Stagger")) { return true; }
					}
					return false;
				};
				Input.DiscardBlocked([&](const FDreamSkillCommand& Cmd)
				{
					return Cmd.Source == Handle && Cmd.At >= Previous && Cmd.At <= Step.Now
						&& Controls.IsBlocked(Slot, Handle.ActionId, Cmd.At - Started, Cmd.Trigger);
				});
			}

			const auto Choice = Frame.Choose(Set.Routes, Input);
			if (!Error.IsEmpty()) { return false; }
			if (Choice.Index == INDEX_NONE)
			{
				if (Choice.Candidates) { Error = TEXT("Ambiguous routes in ") + State.ToString(); return false; }
				if (Frame.bCompleted || State == TEXT("Recover")) { Stop(TEXT("Idle")); }
			}
			else
			{
				const auto& Route = Set.Routes[Choice.Index];
				const auto& Edge = Route.Edge;
				Row.Edge = Edge.Id;
				Row.Trigger = Edge.Trigger;
				Row.Window = Edge.Window;
				Row.RouteId = Route.StableId;
				Row.SourceFile = Edge.SourceFile;
				Row.SourceLine = Edge.SourceLine;
				Row.bOverride = Route.bOverride;
				Row.Candidates = Choice.Candidates;
				Row.CommandId = Choice.CommandId;
				for (const auto& Cmd : Input.Commands())
				{
					if (Cmd.Id == Choice.CommandId) { Row.InputAt = Cmd.At; break; }
				}
				FName Problem = Attempt(Edge.Target, Step);
				Row.Reason = Problem;
				auto Unsupported = [&]()
				{
					if (!Problem.ToString().StartsWith(TEXT("Unsupported"))) { return false; }
					Error = FString::Printf(TEXT("%s:%d %s"), *Edge.SourceFile, Edge.SourceLine, *Problem.ToString());
					return true;
				};
				if (Unsupported()) { return false; }
				if (!Problem.IsNone() && Action && !Edge.Fallback.IsNone())
				{
					Row.bFallback = true;
					Problem = Attempt(Edge.Fallback, Step);
					if (Unsupported()) { return false; }
				}
				using E = EDreamSkillResult;
				if (Problem.IsNone())
				{
					Row.Result = Action ? E::CommittedRunning : E::CommittedFinished;
					Row.bConsumed = Choice.CommandId && (Action && !Row.bFallback
						? Input.ConsumeStarted(Choice.CommandId, Handle, Step.Now) : Input.Consume(Choice.CommandId));
					if (Row.bConsumed) { ++Consumed; }
				}
				else
				{
					Row.Result = Action ? E::RejectedAlive : E::RejectedStopped;
					Input.Tried(Choice.CommandId);
					if (Frame.bCompleted) { Stop(TEXT("Recover")); }
				}
			}

			if (State == TEXT("Dead") || State == TEXT("Hit") || State == TEXT("Recover")) { Input.Clear(); }
			else { Input.EndRound(Step.Now, Handle); }
			Previous = Step.Now;
			Row.State = State;
			Row.Consumed = Consumed;
			Row.Commits = Commits;
			Row.Resources = Balances;
			for (const auto& Pair : Expiry)
			{
				if (Pair.Value > Step.Now) { Row.Cooldowns.Add(Pair.Key, Pair.Value - Step.Now); }
			}
			if (Action)
			{
				Row.Execution = Commits;
				Row.Generation = int32(Handle.Generation);
				Row.LocalMs = int32(Step.Now - Started);
				for (const auto& Window : Action->Windows)
				{
					if (Window.Contains(Row.LocalMs)) { Row.OpenWindows.Add(Window.Id); }
				}
			}
			return true;
		}
	};
}

bool FDreamSkillSimulation::Replay(const UDreamSkillSet& Set, const TArray<FDreamSkillSimStep>& Steps,
	TArray<FDreamSkillSimFrame>& Out, FString& Error)
{
	Out.Reset();
	Error.Reset();
	if (Steps.Num() > MaxSteps) { Error = TEXT("Simulation step budget exceeded."); return false; }
	UE::DreamSkill::Simulation::FRun Run(Set);
	if (!Set.Validate(Error) || !Run.Controls.Bind(Set, Error)) { return false; }
	for (const auto& Step : Steps)
	{
		FDreamSkillSimFrame Row;
		if (!Run.Round(Step, Row, Error))
		{
			Error = FString::Printf(TEXT("Round %d at %lld ms: %s"), Out.Num(), Step.Now, *Error);
			Out.Reset();
			return false;
		}
		Out.Add(MoveTemp(Row));
	}
	return true;
}
