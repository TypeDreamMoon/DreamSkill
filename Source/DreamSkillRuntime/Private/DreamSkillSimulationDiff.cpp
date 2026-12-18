// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSimulation.h"

namespace UE::DreamSkill::Simulation
{
	using FFrame = FDreamSkillSimFrame;

	template<typename Value>
	static FString LedgerDifference(const TCHAR* Label, const TMap<FName, Value>& A, const TMap<FName, Value>& B, int32 Tolerance = 0)
	{
		TArray<FName> Keys;
		A.GetKeys(Keys);
		for (const auto& Pair : B) { if (!A.Contains(Pair.Key)) { Keys.Add(Pair.Key); } }
		Keys.Sort(FNameLexicalLess());
		for (FName Key : Keys)
		{
			const Value* L = A.Find(Key);
			const Value* R = B.Find(Key);
			if (!L || !R || !(FMath::Abs(double(*L) - double(*R)) <= Tolerance))
			{
				return FString::Printf(TEXT("%s.%s expected=%s actual=%s"), Label, *Key.ToString(),
					L ? *FString::SanitizeFloat(double(*L)) : TEXT("absent"), R ? *FString::SanitizeFloat(double(*R)) : TEXT("absent"));
			}
		}
		return {};
	}

	static FString Mismatch(const FFrame& A, const FFrame& B, int32 Tolerance)
	{
		if (A.Now != B.Now) { return TEXT("time"); }
		if (A.Commands != B.Commands || A.Submitted != B.Submitted || A.CommandId != B.CommandId
			|| A.InputAt != B.InputAt || A.Trigger != B.Trigger) { return TEXT("command"); }
		if (A.RouteId != B.RouteId || A.Edge != B.Edge || A.Candidates != B.Candidates || A.bOverride != B.bOverride
			|| A.SourceFile != B.SourceFile || A.SourceLine != B.SourceLine) { return TEXT("route"); }
		if (A.Reason != B.Reason || A.Result != B.Result || A.bFallback != B.bFallback) { return TEXT("decision"); }
		if (A.State != B.State || A.LocalMs != B.LocalMs) { return TEXT("state"); }
		if (A.Execution != B.Execution || A.Generation != B.Generation || A.Commits != B.Commits) { return TEXT("execution"); }
		if (A.Window != B.Window || A.OpenWindows != B.OpenWindows) { return TEXT("windows"); }
		if (A.Consumed != B.Consumed || A.bConsumed != B.bConsumed) { return TEXT("consumption"); }
		FString Problem = LedgerDifference(TEXT("Resources"), A.Resources, B.Resources);
		return Problem.IsEmpty() ? LedgerDifference(TEXT("Cooldowns"), A.Cooldowns, B.Cooldowns, Tolerance) : Problem;
	}

	static FString Describe(const TArray<FFrame>& Frames, int32 Index)
	{
		if (!Frames.IsValidIndex(Index)) { return TEXT("<none>"); }
		const auto& Row = Frames[Index];
		// A quiet sample still points to the route that brought playback here.
		int32 Source = Index;
		while (Source > 0 && Frames[Source].SourceFile.IsEmpty()) { --Source; }
		return FString::Printf(TEXT("%lldms %s+%d #%d.%d command=%llu@%lld %s edge=%s reason=%s %s:%d"),
			Row.Now, *Row.State.ToString(), Row.LocalMs, Row.Execution, Row.Generation, Row.CommandId, Row.InputAt,
			*Row.Trigger.ToString(), *Row.Edge.ToString(), *Row.Reason.ToString(), *Frames[Source].SourceFile, Frames[Source].SourceLine);
	}
}

int32 FDreamSkillSimulation::FirstDifference(const TArray<FDreamSkillSimFrame>& Expected,
	const TArray<FDreamSkillSimFrame>& Actual, FString& Report, int32 CooldownToleranceMs)
{
	using namespace UE::DreamSkill::Simulation;
	Report.Reset();
	for (int32 I = 0; I < FMath::Max(Expected.Num(), Actual.Num()); ++I)
	{
		const FString Field = Expected.IsValidIndex(I) && Actual.IsValidIndex(I)
			? Mismatch(Expected[I], Actual[I], FMath::Max(0, CooldownToleranceMs)) : FString(TEXT("length"));
		if (Field.IsEmpty()) { continue; }
		Report = FString::Printf(TEXT("First difference [%d] %s | previous=%s | expected=%s | actual=%s"), I, *Field,
			*Describe(Expected, I - 1), *Describe(Expected, I), *Describe(Actual, I));
		return I;
	}
	return INDEX_NONE;
}
