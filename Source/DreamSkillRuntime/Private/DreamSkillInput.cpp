// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillInput.h"

void FDreamSkillInput::Reset(int32 BufferMs)
{
	Clear();
	LifetimeMs = FMath::Max(0, BufferMs);
}

void FDreamSkillInput::Clear()
{
	Queue.Reset();
	Held.Reset();
	ReservedId = 0;
	bReservedSuperseded = false;
}

uint64 FDreamSkillInput::Push(FName Trigger, int64 At, const FDreamSkillActionHandle& Source)
{
	if (Trigger.IsNone() || At < 0 || NextId == 0) return 0;
	FDreamSkillCommand Command;
	Command.Id = NextId;
	Command.Trigger = Trigger;
	Command.At = At;
	Command.Source = Source;

	FString Name = Trigger.ToString();
	if (Name.StartsWith(TEXT("Input.")))
	{
		const bool bReleased = Name.RemoveFromEnd(TEXT(".Released"));
		if (Name == TEXT("Input") || Name.EndsWith(TEXT(".")) || Name.Contains(TEXT(".."))) return 0;
		const FName Key(*Name);
		const FHold* Hold = Held.Find(Key);
		if (Hold && Hold->At > At) return 0;
		if (bReleased)
		{
			if (!Hold) return 0;
			Command.Phase = EDreamSkillInputPhase::Released;
			Command.PressId = Hold->Id;
			Held.Remove(Key);
		}
		else
		{
			Command.Phase = EDreamSkillInputPhase::Pressed;
			Command.PressId = Command.Id;
			Held.Add(Key, FHold{Command.Id, At});
		}
	}

	// A pending attempt still owns its ID. A later tap supersedes it for retries only.
	Queue.RemoveAll([&](const FDreamSkillCommand& Earlier)
	{
		if (Earlier.Trigger != Trigger || Earlier.Source != Command.Source) return false;
		if (Earlier.Id != ReservedId) return true;
		bReservedSuperseded = true;
		return false;
	});
	Queue.Add(Command);
	++NextId;
	return Command.Id;
}

bool FDreamSkillInput::Matches(const FDreamSkillCommand& Command, int64 Previous, int64 Now, int64 Open, int64 Close) const
{
	if (!Command.Id || Command.Id == ReservedId || Command.At < 0 || Previous > Now || Now < Command.At || Open >= Close) return false;
	if (LifetimeMs == 0 || Command.Phase == EDreamSkillInputPhase::Signal)
	{
		// Instantaneous commands can be observed in this dispatch, never buffered into another.
		return !Command.bTried && Previous <= Command.At && Open <= Command.At && Command.At < Close;
	}

	// Subtract after choosing a nonnegative intersection point. Adding LifetimeMs to a
	// near-MAX_int64 timestamp would overflow, as would adding one to the inclusive Now.
	const int64 First = Command.bTried ? Now : FMath::Max3(Previous, Command.At, Open);
	return First <= Now && First >= Open && First < Close && First - Command.At < LifetimeMs;
}

void FDreamSkillInput::DiscardBlocked(TFunctionRef<bool(const FDreamSkillCommand&)> IsBlocked)
{
	TSet<uint64> BlockedPresses;
	for (const auto& Cmd : Queue)
	{
		if (Cmd.Id != ReservedId && Cmd.Phase == EDreamSkillInputPhase::Pressed && IsBlocked(Cmd))
		{
			BlockedPresses.Add(Cmd.Id);
			const auto* HeldPress = Held.Find(Cmd.Trigger);
			if (HeldPress && HeldPress->Id == Cmd.Id) { Held.Remove(Cmd.Trigger); }
		}
	}
	Queue.RemoveAll([&](const FDreamSkillCommand& Cmd)
	{
		if (Cmd.Id == ReservedId || Cmd.Phase == EDreamSkillInputPhase::Signal) { return false; }
		return BlockedPresses.Contains(Cmd.PressId) || (Cmd.Phase == EDreamSkillInputPhase::Released && IsBlocked(Cmd));
	});
}

void FDreamSkillInput::Tried(uint64 Id)
{
	for (FDreamSkillCommand& Command : Queue)
	{
		if (Command.Id == Id)
		{
			Command.bTried = true;
			return;
		}
	}
}

bool FDreamSkillInput::Consume(uint64 Id)
{
	if (Id == ReservedId)
	{
		ReservedId = 0;
		bReservedSuperseded = false;
	}
	return Queue.RemoveAll([Id](const FDreamSkillCommand& Command) { return Command.Id == Id; }) != 0;
}

bool FDreamSkillInput::ConsumeStarted(uint64 Id, const FDreamSkillActionHandle& Current, int64 Now)
{
	const auto* Press = Queue.FindByPredicate([Id](const auto& Cmd) { return Cmd.Id == Id; });
	if (!Press) { return false; }
	if (Press->Phase == EDreamSkillInputPhase::Pressed && !Press->bTried && Press->At <= Now &&
		Current.ExecutionId.IsValid() && Current != Press->Source)
	{
		// A hitch may deliver both edges while the old action (often Idle) still owns the
		// queue. Only a committed press can transfer its matching release. Do not carry
		// deferred/retried commands or give a stale release another charge window.
		for (auto& Cmd : Queue)
		{
			if (Cmd.Phase != EDreamSkillInputPhase::Released || Cmd.PressId != Id ||
				Cmd.Source != Press->Source || Cmd.At > Now || Cmd.bTried || Cmd.Id == ReservedId) { continue; }
			Cmd.Source = Current;
			Cmd.At = Now; // The new action starts now. Its first local instant is zero.
			Cmd.bOnEntry = true;
			Cmd.AuthoredLocalMs = INDEX_NONE;
			break;
		}
	}
	return Consume(Id);
}

void FDreamSkillInput::EndRound(int64 Now, const FDreamSkillActionHandle& Current, uint64 Reserved)
{
	bool bFound = false;
	Queue.RemoveAll([&](FDreamSkillCommand& Command)
	{
		if (Command.Source != Current) return true;
		if (Command.Id == Reserved)
		{
			Command.bTried = true;
			bFound = true;
			return false;
		}
		if (Command.Id == ReservedId && bReservedSuperseded) return true;
		if (Command.bOnEntry)
		{
			// Even with a zero-length buffer, the release has not yet had a chance to run.
			Command.bOnEntry = false;
			return false;
		}
		if (Now < Command.At) return false;
		return Command.Phase == EDreamSkillInputPhase::Signal || Now - Command.At >= LifetimeMs;
	});
	const uint64 NextReserved = bFound ? Reserved : 0;
	if (NextReserved != ReservedId) bReservedSuperseded = false;
	ReservedId = NextReserved;
}
