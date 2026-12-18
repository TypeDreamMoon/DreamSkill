// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillLeases.h"

FDreamSkillLeaseTable::~FDreamSkillLeaseTable()
{
	Reset();
}

bool FDreamSkillLeaseTable::FBatch::Live() const
{
	if (!Owner.IsValid()) { return false; }
	for (const auto& Entry : Entries)
	{
		if (!Entry.Key.Target.ResolveObjectPtr()) { return false; }
	}
	return true;
}

bool FDreamSkillLeaseTable::Acquire(UObject* Owner, const FDreamSkillActionHandle& Action,
	TConstArrayView<FDreamSkillLeaseRequest> Requests, FDreamSkillLeaseHandle& Out, FString& Error, FDreamSkillLeaseInfo* Conflict)
{
	check(IsInGameThread());
	Error.Reset();
	FBatch Pending;
	Pending.Handle.Action = Action;
	if (Conflict) { *Conflict = {}; }
	if (bMutating) { Error = TEXT("Cannot acquire during lease cleanup."); return false; }
	TGuardValue<bool> Guard(bMutating, true);
	const auto& Expected = Pending.Handle.Action;
	if (!IsValid(Owner) || !Expected.Owner.IsValid() || !Expected.ExecutionId.IsValid()
		|| Expected.ActionId.IsNone() || !Expected.Generation || Requests.IsEmpty())
	{
		Error = TEXT("A live owner, an action generation and at least one write channel are required.");
		return false;
	}

	// Snapshot inputs before pruning. A restoration callback can invalidate a proposed
	// participant or edit the caller's request list. Paths affect order only, never identity.
	Pending.Owner = Owner;
	TMap<FObjectKey, FString> Paths;
	Pending.Entries.Reserve(Requests.Num());
	for (const auto& Request : Requests)
	{
		if (!IsValid(Request.Target) || Request.Channel.IsNone())
		{
			Error = FString::Printf(TEXT("Role '%s' requires a live target and a write channel."), *Request.Role.ToString());
			return false;
		}
		const FObjectKey Object(Request.Target);
		if (!Paths.Contains(Object)) { Paths.Add(Object, Request.Target->GetPathName()); }
		Pending.Entries.Add(FEntry{{Object, Request.Channel}, Request.Role, Request.Restore});
	}
	Pending.Entries.Sort([&Paths](const FEntry& A, const FEntry& B)
	{
		if (A.Key.Target != B.Key.Target)
		{
			const int32 Order = Paths.FindChecked(A.Key.Target).Compare(Paths.FindChecked(B.Key.Target), ESearchCase::CaseSensitive);
			return Order ? Order < 0 : A.Key.Target < B.Key.Target;
		}
		if (A.Key.Channel != B.Key.Channel) { return A.Key.Channel.LexicalLess(B.Key.Channel); }
		return A.Role.LexicalLess(B.Role);
	});

	PruneExpired();
	if (!Pending.Live()) { Error = TEXT("A participant expired during lease cleanup."); return false; }
	// No key is published until the entire ordered batch passes. A conflict on the last
	// request leaves no partial reservations and invokes no restore on the failed batch.
	for (int32 I = 0; I < Pending.Entries.Num(); ++I)
	{
		const auto& Entry = Pending.Entries[I];
		const auto& Key = Entry.Key;
		if (I && Pending.Entries[I - 1].Key == Key)
		{
			Error = FString::Printf(TEXT("Roles '%s' and '%s' request duplicate channel '%s' on '%s'."),
				*Pending.Entries[I - 1].Role.ToString(), *Entry.Role.ToString(), *Key.Channel.ToString(), *Paths.FindChecked(Key.Target));
			return false;
		}
		if (const auto* Existing = Writers.Find(Key))
		{
			if (Conflict) { *Conflict = *Existing; }
			const auto& Holder = Existing->Handle.Action;
			Error = FString::Printf(TEXT("Role '%s' cannot write '%s' on '%s'. Held by '%s', action '%s', generation %u, role '%s'."),
				*Entry.Role.ToString(), *Key.Channel.ToString(), *Paths.FindChecked(Key.Target),
				*GetPathNameSafe(Existing->Owner.Get()), *Holder.ActionId.ToString(), Holder.Generation, *Existing->Role.ToString());
			return false;
		}
	}

	Pending.Handle.Id = FGuid::NewGuid();
	for (const auto& Entry : Pending.Entries)
	{
		auto& Info = Writers.Add(Entry.Key);
		Info.Handle = Pending.Handle;
		Info.Owner = Pending.Owner;
		Info.Target = Entry.Key.Target.ResolveObjectPtr();
		Info.Channel = Entry.Key.Channel;
		Info.Role = Entry.Role;
	}
	Out = Pending.Handle;
	Batches.Add(MoveTemp(Pending));
	return true;
}

bool FDreamSkillLeaseTable::Handoff(const FDreamSkillLeaseHandle& Current, const FDreamSkillActionHandle& Next, FDreamSkillLeaseHandle& Out)
{
	check(IsInGameThread());
	const auto& From = Current.Action;
	if (bMutating || Next.Owner != From.Owner || Next.ExecutionId != From.ExecutionId || Next.Version != From.Version ||
		Next.ActionId.IsNone() || From.Generation == MAX_uint32 || Next.Generation != From.Generation + 1) { return false; }
	auto* Found = Batches.FindByPredicate([&](const FBatch& Batch) { return Batch.Handle == Current; });
	if (!Found || !Found->Live()) { return false; }
	Found->Handle = FDreamSkillLeaseHandle{FGuid::NewGuid(), Next};
	for (const auto& Entry : Found->Entries) { Writers.FindChecked(Entry.Key).Handle = Found->Handle; }
	Out = Found->Handle;
	return true;
}

bool FDreamSkillLeaseTable::Find(UObject* Target, FName Channel, FDreamSkillLeaseInfo& Out) const
{
	check(IsInGameThread());
	Out = {};
	if (!IsValid(Target)) { return false; }
	const auto* Writer = Writers.Find(FKey{FObjectKey(Target), Channel});
	if (!Writer || !IsCurrent(Writer->Handle)) { return false; }
	Out = *Writer;
	return true;
}

bool FDreamSkillLeaseTable::IsCurrent(const FDreamSkillLeaseHandle& Handle) const
{
	check(IsInGameThread());
	const auto* Found = Batches.FindByPredicate([&](const FBatch& Batch) { return Batch.Handle == Handle; });
	return Found && Found->Live();
}

int32 FDreamSkillLeaseTable::Num() const
{
	check(IsInGameThread());
	int32 Count = 0;
	for (const auto& Batch : Batches)
	{
		if (Batch.Live()) { Count += Batch.Entries.Num(); }
	}
	return Count;
}

void FDreamSkillLeaseTable::Unwind(int32 Index)
{
	check(bMutating);
	// Retire the complete handle before any user code runs. A read from inside a
	// callback can never observe a half-released batch. Mutations remain guarded.
	FBatch Batch = MoveTemp(Batches[Index]);
	Batches.RemoveAt(Index, 1, EAllowShrinking::No);
	for (auto& Entry : Batch.Entries)
	{
		const auto* Current = Writers.Find(Entry.Key);
		if (Current && Current->Handle == Batch.Handle) { Writers.Remove(Entry.Key); }
		else { Entry.Restore = nullptr; }
	}
	for (int32 I = Batch.Entries.Num() - 1; I >= 0; --I)
	{
		auto& Entry = Batch.Entries[I];
		if (UObject* Target = Entry.Key.Target.ResolveObjectPtr(); Target && Entry.Restore) { Entry.Restore(*Target); }
	}
}

bool FDreamSkillLeaseTable::Release(const FDreamSkillLeaseHandle& Handle)
{
	check(IsInGameThread());
	if (bMutating) { return false; }
	const int32 Index = Batches.IndexOfByPredicate([&](const FBatch& Batch) { return Batch.Handle == Handle; });
	if (Index == INDEX_NONE) { return false; }
	TGuardValue<bool> Guard(bMutating, true);
	Unwind(Index);
	return true;
}

int32 FDreamSkillLeaseTable::PruneExpired()
{
	const int32 Before = Batches.Num();
	for (int32 I = Batches.Num() - 1; I >= 0;)
	{
		if (Batches[I].Live()) { --I; continue; }
		Unwind(I);
		// A callback may invalidate a batch already visited. Every restart removes one.
		I = Batches.Num() - 1;
	}
	return Before - Batches.Num();
}

int32 FDreamSkillLeaseTable::Prune()
{
	check(IsInGameThread());
	if (bMutating) { return 0; }
	TGuardValue<bool> Guard(bMutating, true);
	return PruneExpired();
}

void FDreamSkillLeaseTable::Reset()
{
	check(IsInGameThread());
	if (bMutating) { return; }
	TGuardValue<bool> Guard(bMutating, true);
	while (!Batches.IsEmpty()) { Unwind(Batches.Num() - 1); }
}
