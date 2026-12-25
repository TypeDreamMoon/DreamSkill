// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillNetHistory.h"

void FDreamSkillNetHistory::Clear()
{
	Source = {};
	Points.Reset();
	Write = 0;
}

void FDreamSkillNetHistory::Record(const FDreamSkillActionHandle& Current, int64 ServerMs, int32 LocalMs)
{
	if (!Current.ExecutionId.IsValid() || !Current.Generation || ServerMs < 0 || LocalMs < 0) { Clear(); return; }
	if (Source != Current || (Points.Num() && (Previous(0).Server > ServerMs || Previous(0).Local > LocalMs)))
	{
		Clear();
		Source = Current;
	}
	if (Points.Num() && Previous(0).Server == ServerMs)
	{
		// Multiple dispatch rounds can share a world tick. Changed action time is ambiguous.
		if (Previous(0).Local == LocalMs) { return; }
		Clear();
		Source = Current;
	}
	if (Points.Num() < Capacity) { Points.AddDefaulted(); }
	Points[Write] = {ServerMs, LocalMs};
	Write = (Write + 1) % Capacity;
}

int32 FDreamSkillNetHistory::SampleQueued(const FDreamSkillActionHandle& Current, int64 DispatchMs,
	int64 ArrivalMs, int64 RequestMs, int32 NetworkBudgetMs, int32 TotalLimitMs) const
{
	// The frame between the net driver's RPC callback and router tick is not transit.
	// Neither a long server hitch nor a future stamp that aged in Queue earns a sample.
	if (RequestMs < 0 || RequestMs >= ArrivalMs || DispatchMs < ArrivalMs ||
		DispatchMs - ArrivalMs > MaximumGapMs || DispatchMs - RequestMs > FMath::Min(TotalLimitMs, MaximumMs))
	{
		return INDEX_NONE;
	}
	return Sample(Current, ArrivalMs, RequestMs, NetworkBudgetMs);
}

int32 FDreamSkillNetHistory::Sample(const FDreamSkillActionHandle& Current, int64 ServerMs, int64 RequestMs, int32 BudgetMs) const
{
	if (Source != Current || BudgetMs <= 0 || RequestMs < 0 || ServerMs <= RequestMs || Points.IsEmpty() ||
		ServerMs - RequestMs > FMath::Min(BudgetMs, MaximumMs) || Previous(0).Server > ServerMs) { return INDEX_NONE; }
	for (int32 I = 0; I < Points.Num(); ++I)
	{
		const auto& A = Previous(I);
		if (A.Server > RequestMs) { continue; }
		if (A.Server == RequestMs) { return A.Local; }
		if (!I) { return INDEX_NONE; }
		const auto& B = Previous(I - 1);
		const int64 Span = B.Server - A.Server;
		// Don't bridge a long server hitch; the actual path of that clock is unknown.
		if (Span > MaximumGapMs || Span <= 0) { return INDEX_NONE; }
		return A.Local + int32((B.Local - A.Local) * (RequestMs - A.Server) / Span);
	}
	return INDEX_NONE;
}
