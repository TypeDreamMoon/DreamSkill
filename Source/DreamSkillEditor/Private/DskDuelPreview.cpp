// Copyright DreamMoon. All Rights Reserved.

#include "DskDuelPreview.h"
#include "Algo/BinarySearch.h"
#include "DreamSkillSampling.h"

namespace UE::DreamSkill::Editor
{
	namespace Duel
	{
		using EShape = EDreamSkillHitShape;

		struct FSegment
		{
			FVector A, B;
		};

		struct FPair
		{
			FVector Attack, Target;
			double DistanceSq() const { return FVector::DistSquared(Attack, Target); }
			FVector Point(double Radius) const { return Target + (Attack - Target).GetSafeNormal() * Radius; }
		};

		FPair Closest(FSegment Attack, FSegment Target)
		{
			FPair Pair;
			FMath::SegmentDistToSegmentSafe(Attack.A, Attack.B, Target.A, Target.B, Pair.Attack, Pair.Target);
			return Pair;
		}

		// Squared distance between two convex shapes under translation is convex. Its derivative
		// has the sign of dot(closest separation, relative velocity), including parallel spans.
		template <typename TQuery>
		double Nearest(const TQuery& Query, FVector Velocity)
		{
			auto Slope = [&](double T)
			{
				const FPair Pair = Query(T);
				return FVector::DotProduct(Pair.Attack - Pair.Target, Velocity);
			};
			if (Slope(0.) >= 0.) { return 0.; }
			if (Slope(1.) < 0.) { return 1.; }
			double Lo = 0., Hi = 1.;
			for (int32 I = 0; I < 42; ++I)
			{
				const double Mid = (Lo + Hi) * .5;
				if (Slope(Mid) < 0.) { Lo = Mid; } else { Hi = Mid; }
			}
			return Hi;
		}

		FPair ClosestBox(const FTransform& Box, FVector Extent, FSegment Target)
		{
			// Test the actual segment against the oriented box, preserving round capsule corners.
			const FVector Start = Box.InverseTransformPositionNoScale(Target.A);
			const FVector Delta = Box.InverseTransformVectorNoScale(Target.B - Target.A);
			auto Query = [&](double T)
			{
				const FVector Local = Start + T * Delta;
				return FPair{Local.BoundToBox(-Extent, Extent), Local};
			};
			const FPair Pair = Query(Nearest(Query, -Delta));
			return {Box.TransformPositionNoScale(Pair.Attack), Box.TransformPositionNoScale(Pair.Target)};
		}

		struct FQuery
		{
			const FDskDuelTarget& Dummy;
			const FSegment Axis;
			double Fraction = 2.;
			FVector Point = FVector::ZeroVector;

			explicit FQuery(const FDskDuelTarget& In)
				: Dummy(In), Axis{In.Center - FVector::UpVector * (In.HalfHeight - In.Radius),
					In.Center + FVector::UpVector * (In.HalfHeight - In.Radius)} {}

			void Overlap(FPair Pair, double Radius, double At = 1.)
			{
				if (At < Fraction && Pair.DistanceSq() <= FMath::Square(Radius + Dummy.Radius))
				{
					Fraction = At;
					Point = Pair.Point(Dummy.Radius);
				}
			}

			void Sweep(FSegment Old, FVector Move, double Radius, bool bClosing)
			{
				if (Fraction == 0.) { return; }
				const double RangeSq = FMath::Square(Radius + Dummy.Radius);
				auto Query = [&](double T) { return Closest({Old.A + Move * T, Old.B + Move * T}, Axis); };
				const FPair Start = Query(0.);
				if (Start.DistanceSq() <= RangeSq) { Overlap(Start, Radius, 0.); return; }
				double Lo = 0., Hi = Nearest(Query, Move);
				const double MinSq = Query(Hi).DistanceSq();
				if (MinSq > RangeSq) { return; }
				// The first root can be inside the interval even if neither endpoint overlaps.
				// At tangency the minimum itself is the root (including an excluded closing endpoint).
				for (int32 I = 0; MinSq < RangeSq && I < 48; ++I)
				{
					const double Mid = .5 * (Lo + Hi);
					if (Query(Mid).DistanceSq() <= RangeSq) { Hi = Mid; } else { Lo = Mid; }
				}
				if (!bClosing || Hi < 1. - 1.e-12) { Overlap(Query(Hi), Radius, Hi); }
			}
		};

		struct FBlade
		{
			double AtMs = -1.;
			FSegment Span{};
		};
	}

	bool FDskDuelPreview::Build(const FDreamSkillDefinition& Skill, const FDreamSkillAction& Action,
		TConstArrayView<FDskDuelTarget> Targets, TFunctionRef<bool(double, FName, FTransform&)> Lookup, FString& Error)
	{
		using namespace Duel;
		Reset();
		Error.Reset();
		if (Targets.IsEmpty()) { return true; }
		if (Targets.Num() > 16) { Error = TEXT("对战预览最多支持 16 个目标"); return false; }
		for (const auto& Target : Targets)
		{
			if (Target.Center.ContainsNaN() || !FMath::IsFinite(Target.Radius) || !FMath::IsFinite(Target.HalfHeight)
				|| Target.Radius <= 0. || Target.HalfHeight < Target.Radius)
			{
				Error = TEXT("目标胶囊参数无效，半高须包含端盖且不小于半径");
				return false;
			}
		}
		TArray<FDreamSkillHitSample> Schedule;
		if (!FDreamSkillSampling::Build(Skill, Action, Schedule, Error))
		{
			Error = TEXT("命中采样计划无效，请检查命中引用、区间和采样次数");
			return false;
		}
		if (Schedule.Num() > 256) { Error = TEXT("对战预览每个动作最多采样 256 次，含刀轨收尾"); return false; }

		TArray<TArray<FContact>> Result;
		Result.SetNum(Targets.Num());
		TArray<FBlade> Blades;
		Blades.SetNum(Action.HitEvents.Num());
		FDreamSkillSampling Ledger;
		int32 SweepBudget = 16384;
		for (const auto& Step : Schedule)
		{
			const auto& Hit = *Skill.FindHit(Action.HitEvents[Step.EventIndex].Hit);
			const bool bBox = Hit.Shape == EShape::Box;
			const bool bSweep = Hit.Shape == EShape::SocketSweep;
			if ((bBox && (Hit.HalfExtentCm.ContainsNaN() || Hit.HalfExtentCm.GetMin() <= UE_KINDA_SMALL_NUMBER))
				|| (!bBox && (!FMath::IsFinite(Hit.RadiusCm) || Hit.RadiusCm <= UE_KINDA_SMALL_NUMBER))
				|| (Hit.Shape == EShape::Capsule && (!FMath::IsFinite(Hit.HalfHeightCm) || Hit.HalfHeightCm < Hit.RadiusCm)))
			{
				Error = TEXT("碰撞体尺寸无效 · ") + Hit.Id.ToString();
				return false;
			}
			auto Read = [&](FName Name, FTransform& Frame)
			{
				if (Lookup(Step.AtMs, Name, Frame) && Frame.IsValid()) { return true; }
				Error = FString::Printf(TEXT("无法采样挂点 %s · %.2f ms"), *Name.ToString(), Step.AtMs);
				return false;
			};
			FTransform Frame;
			FSegment Span;
			FBlade& Last = Blades[Step.EventIndex];
			int32 Segments = 0;
			if (bSweep)
			{
				FTransform Tip;
				if (!Read(Hit.From, Frame) || !Read(Hit.To, Tip)) { return false; }
				Span = {Frame.GetLocation(), Tip.GetLocation()};
				if (Last.AtMs >= 0.)
				{
					// Match FDreamSkillCollision: translate a capsule, or sweep corresponding blade
					// points at intervals no longer than one radius for a rotating/extending span.
					const FVector Old = Last.Span.B - Last.Span.A, Now = Span.B - Span.A;
					if (!Now.Equals(Old, UE_SMALL_NUMBER))
					{
						const double Required = FMath::Max(Old.Size(), Now.Size()) / Hit.RadiusCm;
						if (!(Required <= 256.)) { Error = TEXT("旋转刀轨超过 256 段，请检查挂点与半径"); return false; }
						Segments = FMath::Max(1, FMath::CeilToInt(Required));
					}
					SweepBudget -= Targets.Num() * (Segments + 1);
					if (SweepBudget < 0) { Error = TEXT("刀轨扫掠次数过多，请减少目标或采样次数"); return false; }
				}
			}
			else
			{
				if (!Read(Hit.Socket.IsNone() ? Hit.Origin : Hit.Socket, Frame)) { return false; }
				const FVector Half = Hit.Shape == EShape::Capsule
					? Frame.GetUnitAxis(EAxis::Z) * (Hit.HalfHeightCm - Hit.RadiusCm) : FVector::ZeroVector;
				Span = {Frame.GetLocation() - Half, Frame.GetLocation() + Half};
			}
			for (int32 I = 0; I < Targets.Num(); ++I)
			{
				FQuery Query(Targets[I]);
				if (bBox) { Query.Overlap(ClosestBox(Frame, Hit.HalfExtentCm, Query.Axis), 0.); }
				else if (!bSweep || Last.AtMs < 0.) { Query.Overlap(Closest(Span, Query.Axis), Hit.RadiusCm); }
				else if (Segments == 0) { Query.Sweep(Last.Span, Span.A - Last.Span.A, Hit.RadiusCm, Step.bClosing); }
				else
				{
					for (int32 J = 0; J <= Segments; ++J)
					{
						const double T = double(J) / Segments;
						const FVector Old = FMath::Lerp(Last.Span.A, Last.Span.B, T);
						Query.Sweep({Old, Old}, FMath::Lerp(Span.A, Span.B, T) - Old, Hit.RadiusCm, Step.bClosing);
					}
					if (!Step.bClosing) { Query.Overlap(Closest(Span, Query.Axis), Hit.RadiusCm); }
				}
				if (Query.Fraction > 1.) { continue; }
				double At = Query.Fraction == 1. ? Step.AtMs : FMath::Lerp(Last.AtMs, Step.AtMs, Query.Fraction);
				// Remove sub-nanosecond root-search noise at exact authored millisecond boundaries.
				const double WholeMs = FMath::RoundToDouble(At);
				if (FMath::IsNearlyEqual(At, WholeMs, 1.e-8)) { At = WholeMs; }
				const uint64 TargetId = I + 1;
				if (!Ledger.Eligible(Step.EventIndex, TargetId, At, Hit.RepeatIntervalMs)) { continue; }
				Ledger.Confirm(Step.EventIndex, TargetId, At);
				Result[I].Add({At, Hit.Id, Query.Point});
			}
			if (bSweep) { Last = {Step.AtMs, Span}; }
		}
		// A closing sweep can discover contacts earlier than already processed point queries.
		for (auto& Timeline : Result)
		{
			Timeline.StableSort([](const FContact& A, const FContact& B) { return A.AtMs < B.AtMs; });
		}
		History = MoveTemp(Result);
		return true;
	}

	void FDskDuelPreview::Sample(int32 AtMs, TArray<FDskDuelState>& Out) const
	{
		Out.Reset(History.Num());
		for (const auto& Timeline : History)
		{
			auto& State = Out.AddDefaulted_GetRef();
			State.Count = Algo::UpperBoundBy(Timeline, double(AtMs), &FContact::AtMs);
			if (!State.Count) { State.Label = TEXT("未命中"); continue; }
			const auto& Contact = Timeline[State.Count - 1];
			State.FirstMs = Timeline[0].AtMs;
			State.LastMs = Contact.AtMs;
			State.Hit = Contact.Hit;
			State.Point = Contact.Point;
			const double Age = FMath::Max(0., AtMs - State.LastMs);
			State.bImpact = Age < FDskDuelState::ImpactMs;
			State.bReacting = Age < FDskDuelState::ReactionMs;
			State.ReactionAlpha = float(FMath::Min(1., Age / FDskDuelState::ReactionMs));
			const TCHAR* Phase = State.bImpact ? TEXT("受击") : State.bReacting ? TEXT("硬直") : TEXT("恢复");
			State.Label = FString::Printf(TEXT("%s · %s × %d · %.0f ms"), Phase, *State.Hit.ToString(), State.Count, State.LastMs);
		}
	}
}
