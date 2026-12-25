// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSpaceBudget.h"
#include "Engine/LocalPlayer.h"

FDreamSkillSpaceBudget::FDreamSkillSpaceBudget(const FDreamSkillSpaceLimits& InLimits)
	: Limits(InLimits)
{
	Limits.TotalBytes = FMath::Max<int64>(0, Limits.TotalBytes);
	Limits.ViewerBytes = FMath::Max<int64>(0, Limits.ViewerBytes);
	Limits.MaxViews = FMath::Clamp(Limits.MaxViews, 0, 1024);
	Limits.SlowFrames = FMath::Clamp(Limits.SlowFrames, 1, 1000000);
	Limits.FastFrames = FMath::Clamp(Limits.FastFrames, 1, 1000000);
	Limits.MissLimit = FMath::Clamp(Limits.MissLimit, 1, 1000000);
	if (!FMath::IsFinite(Limits.MaxReadyMs) || Limits.MaxReadyMs < 0.) { Limits.MaxReadyMs = 0.; }
	if (!FMath::IsFinite(Limits.OverMs) || Limits.OverMs <= 0.) { Limits.OverMs = 22.; }
	if (!FMath::IsFinite(Limits.RecoverMs) || Limits.RecoverMs <= 0. || Limits.RecoverMs >= Limits.OverMs)
	{
		Limits.RecoverMs = Limits.OverMs * .8;
	}
}

bool FDreamSkillSpaceBudget::Observe(uint64 Frame, double WallMs, double GpuMs, ULocalPlayer* Viewer)
{
	check(IsInGameThread());
	if (!FMath::IsFinite(WallMs) || !FMath::IsFinite(GpuMs) || WallMs < 0. || GpuMs < 0. ||
		(WallMs == 0. && GpuMs == 0.) || (Viewer && !IsValid(Viewer))) { return false; }
	FPressure& P = Viewer ? Seats.FindOrAdd(Viewer).Pressure : Device;
	if (P.bSampled && Frame <= P.Frame) { return false; }
	// A long observation gap interrupts a streak. It does not count as recovery.
	if (P.bSampled && Frame - P.Frame > 1) { P.Bad = P.Good = 0; }
	P.bSampled = true;
	P.Frame = Frame;
	P.Ms = FMath::Max(WallMs, GpuMs);
	P.Bad = P.Ms >= Limits.OverMs ? FMath::Min(P.Bad + 1, Limits.SlowFrames) : 0;
	P.Good = P.Ms <= Limits.RecoverMs ? FMath::Min(P.Good + 1, Limits.FastFrames) : 0;
	if (P.Bad >= Limits.SlowFrames) { P.bLimited = true; }
	else if (P.Good >= Limits.FastFrames) { P.bLimited = false; }
	return true;
}

FDreamSkillSpaceGrant FDreamSkillSpaceBudget::Reserve(ULocalPlayer* Viewer, FName Scene, FIntPoint Full,
	FIntPoint Reduced, bool bPreferLow, int64 SceneLimitBytes)
{
	check(IsInGameThread());
	FDreamSkillSpaceGrant Result;
	auto Deny = [&](FName Reason)
	{
		++Stats.Denied;
		Result.bLow = true;
		Result.Reason = Reason;
		return Result;
	};
	if (!IsValid(Viewer) || Scene.IsNone() || Full.GetMin() < 1 || Full.GetMax() > 4096 ||
		Reduced.GetMin() < 1 || Reduced.X > Full.X || Reduced.Y > Full.Y)
	{
		return Deny(TEXT("InvalidRequest"));
	}
	for (auto It = Seats.CreateIterator(); It; ++It)
	{
		if (It.Value().Bytes == 0 && !It.Key().IsValid()) { It.RemoveCurrent(); }
	}

	auto& Seat = Seats.FindOrAdd(Viewer);
	const int64 FullBytes = int64(Full.X) * Full.Y * 4;
	const int64 LowBytes = int64(Reduced.X) * Reduced.Y * 4;
	const int64 TotalLeft = Limits.TotalBytes - Stats.UsedBytes;
	const int64 ViewerLeft = Limits.ViewerBytes - Seat.Bytes;
	Result.LimitBytes = FMath::Max<int64>(0, FMath::Min3(TotalLeft, ViewerLeft, SceneLimitBytes));
	Result.FrameMs = FMath::Max(Device.Ms, Seat.Pressure.Ms);
	Result.bPressure = Device.bLimited || Seat.Pressure.bLimited;
	Result.MaxReadyMs = Limits.MaxReadyMs;
	const bool bBackoff = Seat.Misses.FindRef(Scene) >= Limits.MissLimit;
	auto LimitReason = [&]() -> FName
	{
		if (Result.LimitBytes == TotalLeft) { return TEXT("SharedBytes"); }
		if (Result.LimitBytes == ViewerLeft) { return TEXT("ViewerBytes"); }
		return TEXT("SceneBytes");
	};
	if (Stats.Active >= Limits.MaxViews) { return Deny(TEXT("ViewCount")); }
	if (LowBytes > Result.LimitBytes) { return Deny(LimitReason()); }

	Result.bLow = bPreferLow || FullBytes > Result.LimitBytes || Result.bPressure || bBackoff;
	if (bPreferLow) { Result.Reason = TEXT("RequestedLow"); }
	else if (FullBytes > Result.LimitBytes) { Result.Reason = LimitReason(); }
	else if (Result.bPressure) { Result.Reason = TEXT("FrameTime"); }
	else if (bBackoff) { Result.Reason = TEXT("WarmupRetry"); }
	Result.Size = Result.bLow ? Reduced : Full;
	Result.Bytes = Result.bLow ? LowBytes : FullBytes;
	Result.Ticket = ++LastTicket;
	Leases.Add(Result.Ticket, FLease{Viewer, Scene, Result.Bytes, false});
	Seat.Bytes += Result.Bytes;
	Stats.UsedBytes += Result.Bytes;
	Stats.PeakBytes = FMath::Max(Stats.PeakBytes, Stats.UsedBytes);
	++Stats.Active;
	if (Result.bLow) { ++Stats.Reduced; }
	return Result;
}

bool FDreamSkillSpaceBudget::RecordReady(uint64 Ticket, bool bMissed)
{
	check(IsInGameThread());
	auto* Entry = Leases.Find(Ticket);
	if (!Entry || Entry->bRecorded) { return false; }
	Entry->bRecorded = true;
	auto& State = Seats.FindChecked(Entry->Viewer);
	if (bMissed)
	{
		++Stats.TimedOut;
		int32& Misses = State.Misses.FindOrAdd(Entry->Scene);
		Misses = FMath::Min(Misses + 1, Limits.MissLimit);
	}
	else { State.Misses.Remove(Entry->Scene); }
	return true;
}

bool FDreamSkillSpaceBudget::Release(uint64 Ticket)
{
	check(IsInGameThread());
	FLease Entry;
	if (!Leases.RemoveAndCopyValue(Ticket, Entry)) { return false; }
	Seats.FindChecked(Entry.Viewer).Bytes -= Entry.Bytes;
	Stats.UsedBytes -= Entry.Bytes;
	--Stats.Active;
	return true;
}
