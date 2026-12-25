// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSpaceBudget.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Tests::SpaceBudget
{
	static const FIntPoint Full(1600, 900);
	static const FIntPoint Low(800, 450);
	static constexpr int64 HighBytes = 5760000;
	static constexpr int64 LowBytes = 1440000;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskSpaceBudgetLimits, "DreamSkill.Presentation.Budget.Concurrency",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskSpaceBudgetLimits::RunTest(const FString&)
	{
		TStrongObjectPtr<ULocalPlayer> Left(NewObject<ULocalPlayer>(GEngine, NAME_None, RF_Transient));
		TStrongObjectPtr<ULocalPlayer> Right(NewObject<ULocalPlayer>(GEngine, NAME_None, RF_Transient));
		FDreamSkillSpaceLimits Limits;
		Limits.TotalBytes = HighBytes + LowBytes;
		Limits.ViewerBytes = HighBytes;
		Limits.MaxViews = 2;
		FDreamSkillSpaceBudget Pool(Limits);
		const auto A = Pool.Reserve(Left.Get(), TEXT("Test"), Full, Low);
		const auto B = Pool.Reserve(Left.Get(), TEXT("Other"), Full, Low);
		const auto C = Pool.Reserve(Right.Get(), TEXT("Test"), Full, Low);
		const auto D = Pool.Reserve(Right.Get(), TEXT("Other"), Full, Low);
		TestTrue(TEXT("First preload reserves full surface before showing"), A.Ticket && !A.bLow && A.Bytes == HighBytes);
		TestTrue(TEXT("Seat cap excludes a second preload, not another player"), !B.Ticket && B.Reason == TEXT("ViewerBytes"));
		TestTrue(TEXT("Shared pressure admits a reduced surface"), C.Ticket && C.bLow && C.Size == Low && C.Reason == TEXT("SharedBytes"));
		TestTrue(TEXT("Count cap includes in-flight preloads"), !D.Ticket && D.Reason == TEXT("ViewCount") && Pool.Snapshot().Active == 2);
		TestTrue(TEXT("A release cannot free a replacement"), Pool.Release(A.Ticket) && !Pool.Release(A.Ticket) &&
			Pool.Snapshot().UsedBytes == LowBytes && !Pool.RecordReady(A.Ticket, true));
		TestTrue(TEXT("Other view remains budgeted"), Pool.Snapshot().Active == 1 && Pool.Release(C.Ticket));
		const auto E = Pool.Reserve(Left.Get(), TEXT("Heavy"), Full, Low, false, LowBytes);
		TestTrue(TEXT("Scene cap restricts this binding"), E.Size == Low && E.Reason == TEXT("SceneBytes") && Pool.Release(E.Ticket));
		const auto F = Pool.Reserve(Left.Get(), TEXT("Test"), Full, Low, true);
		TestTrue(TEXT("Explicit low is never promoted"), F.Size == Low && F.Reason == TEXT("RequestedLow") && Pool.Release(F.Ticket));
		TestFalse(TEXT("Even low unavailable"), Pool.Reserve(Left.Get(), TEXT("Heavy"), Full, Low, false, LowBytes - 1).Ticket != 0);
		TestFalse(TEXT("Reject invalid sizes before multiplication"), Pool.Reserve(Left.Get(), TEXT("Heavy"), FIntPoint(MAX_int32, MAX_int32), Low).Ticket != 0);
		const auto End = Pool.Snapshot();
		TestTrue(TEXT("All leases returned and high water preserved"), End.Active == 0 && End.UsedBytes == 0 && End.PeakBytes == Limits.TotalBytes &&
			End.Reduced == 3 && End.Denied == 4);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskSpaceBudgetFeedback, "DreamSkill.Presentation.Budget.Feedback",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskSpaceBudgetFeedback::RunTest(const FString&)
	{
		TStrongObjectPtr<ULocalPlayer> Left(NewObject<ULocalPlayer>(GEngine, NAME_None, RF_Transient));
		TStrongObjectPtr<ULocalPlayer> Right(NewObject<ULocalPlayer>(GEngine, NAME_None, RF_Transient));
		FDreamSkillSpaceLimits Limits;
		Limits.SlowFrames = 3;
		Limits.FastFrames = 4;
		Limits.MaxReadyMs = 350.;
		FDreamSkillSpaceBudget Pool(Limits);
		auto Take = [&](ULocalPlayer* Seat, FName Scene = TEXT("Prism"), bool bMissed = false)
		{
			const auto Grant = Pool.Reserve(Seat, Scene, Full, Low);
			TestTrue(TEXT("One readiness outcome per scene"), Grant.Ticket && Grant.MaxReadyMs == 350. &&
				Pool.RecordReady(Grant.Ticket, bMissed) && !Pool.RecordReady(Grant.Ticket, !bMissed));
			TestTrue(TEXT("Release charged bytes"), Pool.Release(Grant.Ticket));
			return Grant;
		};
		auto Local = [&](uint64 Frame, double Cpu, double Gpu) { return Pool.Observe(Frame, Cpu, Gpu, Left.Get()); };
		TestTrue(TEXT("A duplicate or invalid timestamp cannot manufacture a slow streak"),
			Local(0, 25, 0) && !Local(0, 99, 99) && !Local(1, -1, 23) && Local(2, 23, 0) && Local(3, 22, 0) && !Take(Left.Get()).bLow);
		const auto Original = Pool.Reserve(Left.Get(), TEXT("Prism"), Full, Low);
		TestTrue(TEXT("GPU pressure also counts"), Local(4, 6, 42));
		const auto Pressured = Take(Left.Get());
		TestTrue(TEXT("Real pressure persists until recovery, current view unchanged"), Pressured.bPressure &&
			Pressured.bLow && Pressured.FrameMs == 42. && !Take(Right.Get()).bLow && Pool.Snapshot().UsedBytes == HighBytes);
		TestTrue(TEXT("Original keeps its generation"), Pool.Release(Original.Ticket));
		for (uint64 I = 5; I <= 7; ++I) { Local(I, 8., 0.); }
		TestTrue(TEXT("Three fast frames are insufficient"), Take(Left.Get()).bLow);
		Local(8, 19, 0);
		for (uint64 I = 9; I <= 12; ++I) { Local(I, 1000. / 60., 0.); }
		TestFalse(TEXT("A locked 60 Hz host can recover the high tier"), Take(Left.Get()).bLow);

		Take(Left.Get(), TEXT("Prism"), true);
		Take(Left.Get(), TEXT("Prism"), true);
		TestTrue(TEXT("Late history is per viewer and scene"), !Take(Right.Get()).bLow && !Take(Left.Get(), TEXT("Beach")).bLow &&
			Take(Left.Get()).Reason == TEXT("WarmupRetry") && !Take(Left.Get()).bLow);
		for (uint64 I = 15; I <= 17; ++I) { Pool.Observe(I, 40.); }
		TestTrue(TEXT("Shared pressure throttles both seats"), Take(Left.Get()).bLow && Take(Right.Get()).bLow);
		TestTrue(TEXT("No retained bytes"), Pool.Snapshot().UsedBytes == 0 && Pool.Snapshot().TimedOut == 2);
		return !HasAnyErrors();
	}
}
#endif
