// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillMotionDriver.h"

#include "Animation/AnimMontage.h"
#include "Curves/CurveFloat.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "MotionWarpingComponent.h"

void FDreamSkillDisplacementSource::PrepareRootMotion(float SimulationTime, float MovementTickTime,
	const ACharacter& Character, const UCharacterMovementComponent& MoveComponent)
{
	// CMC may extend SimulationTime slightly beyond Duration to force expiry. Clamp the
	// sampling interval, then spread just that displacement over the full movement tick.
	const auto Sample = [this](float Time)
	{
		const float Alpha = FMath::Clamp(Time / Duration, 0.f, 1.f);
		return StrengthOverTime ? StrengthOverTime->GetFloatValue(Alpha) : Alpha;
	};
	const float Next = GetTime() + SimulationTime;
	const float Delta = Sample(Next) - Sample(GetTime());
	RootMotionParams.Clear();
	RootMotionParams.Set(FTransform(MovementTickTime > UE_SMALL_NUMBER && FMath::IsFinite(Delta)
		? Force * (Delta / MovementTickTime) : FVector::ZeroVector));
	SetTime(Next);
}

namespace UE::DreamSkill::Motion
{
	// An older driver's restore must never overwrite a second driver's claim to the same component.
	static TSet<TWeakObjectPtr<UMotionWarpingComponent>> ActiveWarps;

	static bool HasWriter(const FRootMotionSourceGroup& Group)
	{
		auto Live = [](const TSharedPtr<FRootMotionSource>& Source)
		{
			return Source && !Source->Status.HasFlag(ERootMotionSourceStatusFlags::Finished)
				&& !Source->Status.HasFlag(ERootMotionSourceStatusFlags::MarkedForRemoval);
		};
		return Group.RootMotionSources.ContainsByPredicate(Live) || Group.PendingAddRootMotionSources.ContainsByPredicate(Live);
	}

	static bool HasWindow(const UMotionWarpingComponent& Warp, const FAnimMontageInstance& Instance, FName Name)
	{
		for (const auto* Modifier : Warp.GetModifiers())
		{
			const auto* Adjust = Cast<URootMotionModifier_Warp>(Modifier);
			if (Adjust && Adjust->GetAnimation() == Instance.Montage && Adjust->WarpTargetName == Name
				&& Adjust->GetState() != ERootMotionModifierState::Disabled
				&& Adjust->GetState() != ERootMotionModifierState::MarkedForRemoval
				&& Adjust->EndTime > Instance.GetPosition()) { return true; }
		}
		TArray<FMotionWarpingWindowData> Windows;
		UMotionWarpingUtilities::GetMotionWarpingWindowsForWarpTargetFromAnimation(Instance.Montage, Name, Windows);
		return Windows.ContainsByPredicate([&](const FMotionWarpingWindowData& W) { return W.EndTime > Instance.GetPosition(); });
	}
}

struct FDreamSkillMotionDriver::FBinding
{
	FDreamSkillActionHandle Handle;
	TWeakObjectPtr<UCharacterMovementComponent> Move;
	TWeakPtr<FRootMotionSource> Source;
	TWeakObjectPtr<UMotionWarpingComponent> Warp;
	int32 MontageId = INDEX_NONE;
	FMotionWarpingTarget Installed;
	TOptional<FMotionWarpingTarget> Previous;
};

FDreamSkillMotionDriver::FDreamSkillMotionDriver() = default;

FDreamSkillMotionDriver::~FDreamSkillMotionDriver()
{
	if (Binding) { Stop(Binding->Handle); }
}

FName FDreamSkillMotionDriver::Start(ACharacter& Character, const FDreamSkillActionHandle& Handle,
	const FDreamSkillMotion& Motion, const FVector& WorldTarget, const UCurveFloat* Curve, int32 ElapsedMs)
{
	using namespace UE::DreamSkill::Motion;
	using ESource = EDreamSkillMotionSource;
	check(IsInGameThread());
	if (Binding) { return TEXT("MotionAlreadyBound"); }
	if (!Handle.ExecutionId.IsValid() || Motion.StartMs < 0 || Motion.EndMs <= Motion.StartMs
		|| ElapsedMs < 0 || ElapsedMs >= Motion.EndMs - Motion.StartMs || Motion.Axes != 3
		|| WorldTarget.ContainsNaN() || (Motion.Source != ESource::RootMotion && Motion.Target.IsNone()))
	{
		return TEXT("InvalidMotion");
	}
	auto* Move = Character.GetCharacterMovement();
	if (!IsValid(Move) || !Move->IsRegistered() || !Move->IsActive()) { return TEXT("MissingMovement"); }
	if (HasWriter(Move->CurrentRootMotion)) { return TEXT("MotionConflict"); }

	auto New = MakeUnique<FBinding>();
	New->Handle = Handle;
	New->Move = Move;
	if (Motion.Source == ESource::RootMotionSource)
	{
		if (Character.IsPlayingRootMotion() || Move->HasAnimRootMotion()) { return TEXT("MotionConflict"); }
		const FVector Direction = WorldTarget.GetSafeNormal2D();
		if (Direction.IsNearlyZero() || !FMath::IsFinite(Motion.DistanceCm) || Motion.DistanceCm <= 0.f)
		{
			return TEXT("InvalidDisplacement");
		}
		if (!Motion.Curve.IsNone() && (!IsValid(Curve) || !FMath::IsNearlyZero(Curve->GetFloatValue(0.f))
			|| !FMath::IsNearlyEqual(Curve->GetFloatValue(1.f), 1.f))) { return TEXT("InvalidMotionCurve"); }

		auto Source = MakeShared<FDreamSkillDisplacementSource>();
		Source->InstanceName = Motion.Target;
		Source->Priority = 100;
		Source->AccumulateMode = ERootMotionAccumulateMode::Override;
		Source->Force = Direction * Motion.DistanceCm;
		Source->Duration = (Motion.EndMs - Motion.StartMs) * 0.001f;
		Source->SetTime(ElapsedMs * 0.001f);
		if (!Motion.Curve.IsNone())
		{
			Source->StrengthOverTime = DuplicateObject(Curve, GetTransientPackage());
		}
		Source->Settings.UnSetFlag(ERootMotionSourceSettingsFlags::DisablePartialEndTick);
		Source->Settings.SetFlag(ERootMotionSourceSettingsFlags::IgnoreZAccumulate);
		Source->FinishVelocityParams.Mode = ERootMotionFinishVelocityMode::ClampVelocity;
		Source->FinishVelocityParams.ClampVelocity = 0.f;
		if (Move->ApplyRootMotionSource(Source) == static_cast<uint16>(ERootMotionSourceID::Invalid))
		{
			return TEXT("MotionApplyFailed");
		}
		New->Source = Source;
	}
	else if (Motion.Source == ESource::Warp || Motion.Source == ESource::RootMotion)
	{
		const auto* Instance = Character.GetRootMotionAnimMontageInstance();
		if (!Instance || !Instance->IsPlaying() || Instance->IsRootMotionDisabled()
			|| !Character.IsPlayingRootMotion()) { return TEXT("MissingRootMontage"); }
		New->MontageId = Instance->GetInstanceID();
		if (Motion.Source == ESource::Warp)
		{
			auto* Warp = Character.FindComponentByClass<UMotionWarpingComponent>();
			if (!IsValid(Warp) || !Warp->IsRegistered() || !Warp->GetOwnerAdapter()) { return TEXT("MissingWarpAdapter"); }
			if (ActiveWarps.Contains(Warp)) { return TEXT("MotionConflict"); }
			if (!HasWindow(*Warp, *Instance, Motion.Target)) { return TEXT("MissingWarpWindow"); }
			if (!FMath::IsFinite(Motion.StopDistanceCm) || Motion.StopDistanceCm < 0.f) { return TEXT("InvalidStopDistance"); }

			const FVector Origin = Character.GetActorLocation();
			const FVector Offset = WorldTarget - Origin;
			const double Travel = FMath::Max(0.0, Offset.Size2D() - Motion.StopDistanceCm);
			New->Warp = Warp;
			if (const auto* Previous = Warp->FindWarpTarget(Motion.Target)) { New->Previous = *Previous; }
			New->Installed = FMotionWarpingTarget(Motion.Target, FTransform(Origin + Offset.GetSafeNormal2D() * Travel));
			ActiveWarps.Add(Warp);
			Warp->AddOrUpdateWarpTarget(New->Installed);
		}
	}
	else { return TEXT("InvalidMotion"); }
	Binding = MoveTemp(New);
	return NAME_None;
}

bool FDreamSkillMotionDriver::Stop(const FDreamSkillActionHandle& Handle, bool bInterrupted)
{
	using namespace UE::DreamSkill::Motion;
	check(IsInGameThread());
	if (!Binding || Binding->Handle != Handle) { return false; }
	auto Old = MoveTemp(Binding);
	auto* Move = Old->Move.Get();
	if (auto Source = Old->Source.Pin())
	{
		// IDs can wrap, names can be shared. A naturally expired source needs no removal.
		if (Move && Move->GetRootMotionSourceByID(Source->LocalID) == Source)
		{
			Move->RemoveRootMotionSourceByID(Source->LocalID);
		}
	}
	if (!Old->Installed.Name.IsNone())
	{
		ActiveWarps.Remove(Old->Warp);
		if (auto* Warp = Old->Warp.Get())
		{
			const auto* Current = Warp->FindWarpTarget(Old->Installed.Name);
			if (Current && *Current == Old->Installed)
			{
				if (Old->Previous) { Warp->AddOrUpdateWarpTarget(*Old->Previous); }
				else { Warp->RemoveWarpTarget(Old->Installed.Name); }
			}
		}
	}
	if (bInterrupted && Move && Old->MontageId != INDEX_NONE && !HasWriter(Move->CurrentRootMotion))
	{
		const auto* Owner = Move->GetCharacterOwner();
		const auto* Instance = Owner ? Owner->GetRootMotionAnimMontageInstance() : nullptr;
		if (Instance && Instance->GetInstanceID() == Old->MontageId)
		{
			Move->Velocity.X = Move->Velocity.Y = 0.0;
		}
	}
	return true;
}
