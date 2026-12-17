// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillMontagePlayer.h"

#include "Abilities/GameplayAbility.h"
#include "AbilitySystemComponent.h"
#include "Animation/AnimInstance.h"

struct FDreamSkillMontagePlayer::FSession
{
	struct FLive
	{
		int32 Id = INDEX_NONE;
		bool bStarted = false;
	};

	FDreamSkillActionHandle Handle;
	FDreamSkillPlayback Plan;
	TWeakObjectPtr<UAnimInstance> Anim;
	TWeakObjectPtr<UAbilitySystemComponent> ASC;
	TWeakObjectPtr<UGameplayAbility> Ability;
	TArray<FLive> Live;
	int32 Master = INDEX_NONE;
	int32 LocalMs = 0;
	float LastPosition = 0.f, LastTravel = 0.f, LastPrevious = 0.f;
	int32 Cycles = 0;
	TSharedPtr<int32> SectionReturns;

	bool Prepare(FString& Error)
	{
		if (!Anim.IsValid() || !Handle.ExecutionId.IsValid() || Plan.DurationMs <= 0)
		{
			Error = TEXT("Playback requires an animation instance, an execution ID and positive action duration.");
			return false;
		}
		if (ASC.IsValid() != Ability.IsValid() || (Ability.IsValid() && (!Ability->IsInstantiated() || !Ability->IsActive()
			|| Ability->GetAbilitySystemComponentFromActorInfo() != ASC.Get() || !ASC->AbilityActorInfo.IsValid()
			|| ASC->AbilityActorInfo->GetAnimInstance() != Anim.Get())))
		{
			Error = TEXT("The active ability, ASC and animation instance must belong to the same playback owner.");
			return false;
		}
		Live.SetNum(Plan.Layers.Num());
		for (int32 I = 0; I < Plan.Layers.Num(); ++I)
		{
			const auto& Bound = Plan.Layers[I];
			const auto& Layer = Bound.Layer;
			const auto* Asset = Bound.Montage.Get();
			const bool bMaster = Layer.Sync == EDreamSkillSync::Master;
			if (!IsValid(Asset) || !Asset->GetSkeleton() || Asset->GetNumSections() == 0 || Asset->SlotAnimTracks.IsEmpty()
				|| !(Bound.StartSeconds >= 0.f && Bound.EndSeconds > Bound.StartSeconds && Bound.EndSeconds <= Asset->GetPlayLength() + UE_KINDA_SMALL_NUMBER)
				|| Layer.StartMs < 0 || Layer.StartMs >= Layer.EndMs || Layer.EndMs > Plan.DurationMs
				|| (!Layer.Section.IsNone() && !Asset->IsValidSectionName(Layer.Section))
				|| (!Layer.Group.IsNone() && Layer.Group != Asset->GetGroupName())
				|| (!bMaster && Asset->HasRootMotion()))
			{
				Error = TEXT("Invalid bound montage, section, group or secondary root motion on ") + Layer.Channel.ToString();
				return false;
			}
			if (bMaster)
			{
				if (Master != INDEX_NONE || Layer.StartMs != 0 || Layer.EndMs != Plan.DurationMs)
				{
					Error = TEXT("Only one master may drive the entire action.");
					return false;
				}
				Master = I;
				LastPosition = Bound.StartSeconds;
			}
			// Binding can discover group collisions that were unknown at plan construction.
			for (int32 J = 0; J < I; ++J)
			{
				const auto& Other = Plan.Layers[J];
				if (Other.Layer.StartMs < Layer.EndMs && Layer.StartMs < Other.Layer.EndMs
					&& Other.Montage->GetGroupName() == Asset->GetGroupName())
				{
					Error = TEXT("Concurrent montages share the slot group ") + Asset->GetGroupName().ToString();
					return false;
				}
			}
		}
		return true;
	}

	FAnimMontageInstance* Current(int32 I) const
	{
		if (!Anim.IsValid() || Live[I].Id == INDEX_NONE) { return nullptr; }
		auto* Instance = Anim->GetActiveInstanceForMontage(Plan.Layers[I].Montage.Get());
		return Instance && Instance->GetInstanceID() == Live[I].Id ? Instance : nullptr;
	}

	void Release(int32 I)
	{
		if (!Current(I)) { return; }
		Live[I].Id = INDEX_NONE;
		auto* Asset = Plan.Layers[I].Montage.Get();
		if (I == Master && ASC.IsValid() && ASC->AbilityActorInfo.IsValid() && ASC->AbilityActorInfo->GetAnimInstance() == Anim.Get()
			&& ASC->GetCurrentMontage() == Asset && ASC->GetAnimatingAbility() == Ability.Get())
		{
			ASC->CurrentMontageStop(0.f);
			if (ASC.IsValid() && Ability.IsValid() && !ASC->GetCurrentMontage()) { ASC->ClearAnimatingAbility(Ability.Get()); }
		}
		else
		{
			Anim->Montage_Stop(0.f, Asset);
		}
	}

	void ReleaseAll()
	{
		for (int32 I = 0; I < Live.Num(); ++I) { Release(I); }
	}

	bool Play(int32 I, float Position, FString& Error)
	{
		const auto& Bound = Plan.Layers[I];
		const auto& Layer = Bound.Layer;
		auto* Asset = Bound.Montage.Get();
		const bool bDriven = Layer.Sync == EDreamSkillSync::Normalized;
		// Fit a non-looping master (or its selected section) to the authored duration at
		// normal speed. Subsequent rate changes affect gameplay through the actual playhead.
		float Rate = bDriven ? 0.f : 1.f;
		if (I == Master && !Layer.bLoop)
		{
			if (!FMath::IsFinite(Asset->RateScale) || Asset->RateScale <= 0.f) { Error = TEXT("Invalid master rate."); return false; }
			Rate = (Bound.EndSeconds - Bound.StartSeconds) / (Plan.DurationMs * 0.001f * Asset->RateScale);
		}
		const float Length = I == Master && ASC.IsValid()
			? ASC->PlayMontage(Ability.Get(), Ability->GetCurrentActivationInfo(), Asset, Rate, NAME_None, Position)
			: Anim->Montage_Play(Asset, Rate, EMontagePlayReturnType::MontageLength, Position);
		auto* Instance = Length > 0.f && Anim.IsValid() ? Anim->GetActiveInstanceForMontage(Asset) : nullptr;
		if (!Instance)
		{
			Error = TEXT("Could not start montage on channel ") + Layer.Channel.ToString();
			return false;
		}
		Live[I].Id = Instance->GetInstanceID();
		Live[I].bStarted = true;

		// Only this instance is changed. A named section plays by itself; otherwise follow
		// the physical track in order. Hold the master until the host sees the final position.
		if (I == Master || bDriven) { Instance->bEnableAutoBlendOut = false; }
		const int32 First = Layer.Section.IsNone() ? 0 : Asset->GetSectionIndex(Layer.Section);
		const int32 Last = Layer.Section.IsNone() ? Asset->GetNumSections() - 1 : First;
		for (int32 Section = First; Section <= Last; ++Section)
		{
			const int32 Next = Section < Last ? Section + 1 : (Layer.bLoop ? First : INDEX_NONE);
			if (!Instance->SetNextSectionID(Section, Next))
			{
				Error = TEXT("Could not configure montage sections on ") + Layer.Channel.ToString();
				return false;
			}
		}
		if (I == Master && Layer.bLoop && !Instance->OnMontageSectionChanged.IsBound())
		{
			// The queued delegate owns only this playback's counter. Late events cannot reach a replacement.
			SectionReturns = MakeShared<int32>(0);
			Instance->OnMontageSectionChanged.BindLambda([Counter = SectionReturns, Entry = Asset->GetSectionName(First)](UAnimMontage*, FName Name, bool)
			{
				if (Name == Entry) { ++*Counter; }
			});
		}
		return true;
	}

	bool Schedule(FString& Error)
	{
		// Release outgoing intervals before starting adjacent ones in the same group.
		for (int32 I = 0; I < Live.Num(); ++I)
		{
			if (LocalMs >= Plan.Layers[I].Layer.EndMs) { Release(I); }
		}
		for (int32 I = 0; I < Live.Num(); ++I)
		{
			const auto& Bound = Plan.Layers[I];
			const auto& Layer = Bound.Layer;
			if (I == Master || LocalMs < Layer.StartMs || LocalMs >= Layer.EndMs) { continue; }
			const float Span = Bound.EndSeconds - Bound.StartSeconds;
			const int32 Elapsed = LocalMs - Layer.StartMs;
			if (Layer.Sync == EDreamSkillSync::Normalized)
			{
				const float Phase = float(Elapsed) / (Layer.EndMs - Layer.StartMs);
				const float Position = Bound.StartSeconds + Phase * Span;
				if (!Live[I].bStarted && !Play(I, Position, Error)) { return false; }
				if (auto* Instance = Current(I)) { Instance->SetPosition(Position); }
			}
			else if (!Live[I].bStarted)
			{
				// Correct only the first tick's overshoot. Independent clips then run on native time.
				float Offset = Elapsed * 0.001f * Bound.Montage->RateScale;
				if (Layer.bLoop) { Offset = FMath::Fmod(Offset, Span); }
				if (Offset >= Span) { continue; }
				if (!Play(I, Bound.StartSeconds + Offset, Error)) { return false; }
			}
		}
		return true;
	}

	bool Advance(int32 FallbackMs, FString& Error)
	{
		if (LocalMs == Plan.DurationMs) { return true; }
		if (!Anim.IsValid()) { Error = TEXT("Animation instance expired."); return false; }
		if (Master == INDEX_NONE)
		{
			LocalMs = FMath::Clamp(FallbackMs, LocalMs, Plan.DurationMs);
		}
		else
		{
			const auto* Instance = Current(Master);
			if (!Instance) { Error = TEXT("The master montage was interrupted or replaced."); return false; }
			const auto& Bound = Plan.Layers[Master];
			const float Position = Instance->GetPosition();
			const double Span = double(Bound.EndSeconds) - Bound.StartSeconds;
			double Offset = double(Position) - Bound.StartSeconds;
			double Milliseconds;
			if (Bound.Layer.bLoop)
			{
				// Montage-only ticking may not dispatch section delegates. Unwrap the sampled
				// position too, accounting for a long tick that traversed several cycles.
				const float Travel = Instance->GetDeltaMoved();
				const float Previous = Instance->GetPreviousPosition();
				const bool bNewSample = Position != LastPosition || Previous != LastPrevious || Travel != LastTravel;
				if (bNewSample && Travel > 0.f)
				{
					// A full cycle can finish at the exact previous position. Only count a
					// native advance, not a seek that left the last delta record unchanged.
					const double Wraps = (double(Previous) + Travel - Position) / Span;
					const int32 Whole = FMath::RoundToInt32(Wraps);
					if (FMath::IsNearlyEqual(Wraps, double(Whole), 0.0001))
					{
						Cycles += FMath::Max(Position < LastPosition ? 1 : 0, Whole);
					}
				}
				LastTravel = Travel;
				LastPrevious = Previous;
				if (SectionReturns) { Cycles = FMath::Max(Cycles, *SectionReturns); }
				Milliseconds = (Cycles * Span + Offset) * 1000.0;
			}
			else
			{
				// UE parks a completed section just before its end to avoid entering the next one.
				if (!Instance->IsPlaying() && Bound.EndSeconds - Position < UE_KINDA_SMALL_NUMBER) { Offset = Span; }
				Milliseconds = Offset / Span * Plan.DurationMs;
			}
			LastPosition = Position;
			LocalMs = int32(FMath::Clamp<int64>(FMath::RoundToInt64(Milliseconds), LocalMs, Plan.DurationMs));
		}
		return Schedule(Error);
	}
};

FDreamSkillMontagePlayer::FDreamSkillMontagePlayer() = default;

FDreamSkillMontagePlayer::~FDreamSkillMontagePlayer()
{
	if (Session && IsInGameThread()) { bBusy = true; Session->ReleaseAll(); }
}

bool FDreamSkillMontagePlayer::Start(UAnimInstance* Anim, UAbilitySystemComponent* ASC, UGameplayAbility* Ability,
	const FDreamSkillActionHandle& Handle, const FDreamSkillPlayback& Data, FString& Error)
{
	Error.Reset();
	if (bBusy || (Session && Session->Handle.ExecutionId == Handle.ExecutionId && Session->Handle.Owner == Handle.Owner
		&& Handle.Generation <= Session->Handle.Generation))
	{
		Error = TEXT("Busy, stale or duplicate action playback.");
		return false;
	}
	TGuardValue<bool> Guard(bBusy, true);
	auto Next = MakeUnique<FSession>();
	Next->Handle = Handle;
	Next->Plan = Data;
	Next->Anim = Anim;
	Next->ASC = ASC;
	Next->Ability = Ability;
	if (!Next->Prepare(Error)) { return false; }
	const int32 Master = Next->Master;
	if ((Master != INDEX_NONE && !Next->Play(Master, Next->Plan.Layers[Master].StartSeconds, Error)) || !Next->Schedule(Error))
	{
		Next->ReleaseAll();
		return false;
	}
	if (Session) { Session->ReleaseAll(); }
	Session = MoveTemp(Next);
	return true;
}

bool FDreamSkillMontagePlayer::Update(const FDreamSkillActionHandle& Handle, int32 FallbackMs, int32& OutLocalMs, FString& Error)
{
	Error.Reset();
	if (bBusy || !Session || Session->Handle != Handle) { Error = TEXT("Stale or busy action playback."); return false; }
	TGuardValue<bool> Guard(bBusy, true);
	if (!Session->Advance(FallbackMs, Error))
	{
		Session->ReleaseAll();
		Session.Reset();
		return false;
	}
	OutLocalMs = Session->LocalMs;
	return true;
}

bool FDreamSkillMontagePlayer::Stop(const FDreamSkillActionHandle& Handle)
{
	if (bBusy || !Session || Session->Handle != Handle) { return false; }
	TGuardValue<bool> Guard(bBusy, true);
	Session->ReleaseAll();
	Session.Reset();
	return true;
}

TArray<FDreamSkillLayerSample> FDreamSkillMontagePlayer::Samples() const
{
	TArray<FDreamSkillLayerSample> Result;
	if (Session)
	{
		for (int32 I = 0; I < Session->Live.Num(); ++I)
		{
			if (const auto* Instance = Session->Current(I))
			{
				const auto& Bound = Session->Plan.Layers[I];
				const float Position = Instance->GetPosition();
				const float Phase = FMath::Clamp((Position - Bound.StartSeconds) / (Bound.EndSeconds - Bound.StartSeconds), 0.f, 1.f);
				Result.Add(FDreamSkillLayerSample{ Bound.Layer.Channel, Instance->GetInstanceID(), Position, Phase, Instance->GetWeight() });
			}
		}
	}
	return Result;
}
