// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillStagePlayer.h"

#include "Components/ActorComponent.h"
#include "UObject/GarbageCollection.h"

#if DSK_WITH_STAGE
#include "DreamStageAsset.h"
#include "DreamStageDirector.h"
#include "GameFramework/Actor.h"
#include <cmath>

namespace UE::DreamSkill::Presentation
{
	// Gameplay owns the actor and simulation. The feedback sink owns positional cues and sockets.
	static bool ExcludeFromStage(const FDnaStageEntry& Entry)
	{
		using ETrack = EDnaStageTrack;
		using EVerb = EDnaStageVerb;
		return Entry.Track == ETrack::Game || Entry.Track == ETrack::Blocking || Entry.Track == ETrack::Anim
			|| Entry.Verb == EVerb::Spawn || Entry.Verb == EVerb::StopVfx
			|| Entry.Verb == EVerb::Sound || Entry.Verb == EVerb::Shake;
	}

	static void AdvanceTo(UDreamStageDirector& Player, float Target)
	{
		const float Current = Player.GetSeconds();
		if (Current >= Target) { return; }
		// A rounded-down increment must not miss a cut or leave an exact end waiting for another frame.
		const float Delta = Target - Current;
		Player.Advance(Current + Delta < Target ? std::nextafter(Delta, Target) : Delta);
	}
}
#endif

FDreamSkillStagePlayer::~FDreamSkillStagePlayer()
{
	if (IsInGameThread() && !IsGarbageCollecting()) { Reset(); }
}

UActorComponent* FDreamSkillStagePlayer::Director() const
{
	return Component.Get();
}

uint32 FDreamSkillStagePlayer::Number() const
{
#if DSK_WITH_STAGE
	// Query the actual play on every operation. End callbacks can synchronously open another stage.
	const auto* Player = Cast<UDreamStageDirector>(Director());
	if (Player && Player->GetPlayNumber() == PlayNumber) { return PlayNumber; }
#endif
	return 0;
}

bool FDreamSkillStagePlayer::Start(AActor* Owner, const FDreamSkillActionHandle& Handle,
	const UDataAsset* Asset, const TMap<FName, AActor*>& Roles, FString& Error)
{
#if DSK_WITH_STAGE
	using namespace UE::DreamSkill::Presentation;
	const auto* Source = Cast<UDreamStageAsset>(Asset);
	if (bStarting || !IsValid(Owner) || !Owner->GetWorld() || !Handle.ExecutionId.IsValid() || !IsValid(Source)
		|| Source->GetStage().bLineRelative || !FMath::IsFinite(Source->GetStage().Duration) || Source->GetStage().Duration <= 0.f)
	{
		Error = TEXT("A skill stage requires a live actor, action and absolute-time stage asset.");
		return false;
	}
	if (Action.Owner == Handle.Owner && Action.ExecutionId == Handle.ExecutionId && Action.Generation >= Handle.Generation)
	{
		Error = TEXT("Duplicate or stale stage request.");
		return false;
	}

	TGuardValue<bool> Guard(bStarting, true);
	FDnaStageData Stage = Source->GetStage();
	Stage.Entries.RemoveAll(ExcludeFromStage);
	Stage.Restore.RemoveAll(ExcludeFromStage);

	auto* Player = Cast<UDreamStageDirector>(Director());
	if (Player)
	{
		Player->StopPlay(PlayNumber, EDnaStageEnd::Replaced);
		Player->OnPlayEnded.Remove(Ended);
		// A third party may have started a play on this component during the unwind.
		if (!IsValid(Player) || Player->IsPlaying() || Player->GetOwner() != Owner || !Player->IsRegistered())
		{
			if (IsValid(Player) && !Player->IsPlaying()) { Player->DestroyComponent(); }
			Player = nullptr;
			Component.Reset();
		}
	}
	if (!Player && !bResetPending && IsValid(Owner))
	{
		Player = NewObject<UDreamStageDirector>(Owner, NAME_None, RF_Transient);
		Component = Player;
		Player->RegisterComponent();
	}

	PlayNumber = 0;
	if (IsValid(Owner) && IsValid(Player) && Player->IsRegistered() && !bResetPending)
	{
		Player->bManualAdvance = true;
		TArray<FName> Names;
		for (const auto& Pair : Roles)
		{
			if (!Pair.Key.IsNone() && IsValid(Pair.Value) && Pair.Value->GetWorld() == Owner->GetWorld())
			{
				Names.Add(Pair.Key);
				Player->BindActor(Pair.Key, Pair.Value);
			}
		}
		Action = Handle;
		LastMs = 0;
		Duration = Stage.Duration;
		TailSeconds = 0.0;
		bRestoring = false;
		PlayNumber = Player->Play(Stage);
		// Do not capture this bridge. The director may outlive its owner during level teardown.
		auto Release = [Weak = TWeakObjectPtr<UDreamStageDirector>(Player), Names = MoveTemp(Names),
			Expected = PlayNumber](uint32 EndedNumber, EDnaStageEnd)
		{
			auto* Live = Weak.Get();
			if (!Live || Live->IsPlaying() || EndedNumber != Expected) { return; }
			for (FName Name : Names) { Live->UnbindActor(Name); }
			Live->bManualAdvance = false;
		};
		if (IsPlaying())
		{
			Ended = Player->OnPlayEnded.AddLambda(MoveTemp(Release));
			if (!bResetPending)
			{
				Error.Reset();
				return true;
			}
		}
		else { Release(PlayNumber, EDnaStageEnd::Stopped); }
	}
	bStarting = false;
	Reset();
	Error = TEXT("The skill stage was interrupted or could not start.");
#else
	Error = TEXT("DreamStage is unavailable.");
#endif
	return false;
}

bool FDreamSkillStagePlayer::Advance(const FDreamSkillActionHandle& Handle, int32 LocalMs)
{
#if DSK_WITH_STAGE
	if (Action != Handle || !IsPlaying() || bRestoring || LocalMs <= LastMs
		|| LocalMs > FMath::RoundToInt64(double(Duration) * 1000.0))
	{
		return false;
	}
	LastMs = LocalMs;
	const float Target = FMath::Min(Duration, float(LocalMs) / 1000.f);
	UE::DreamSkill::Presentation::AdvanceTo(*CastChecked<UDreamStageDirector>(Director()), Target);
	return true;
#else
	return false;
#endif
}

bool FDreamSkillStagePlayer::Finish(const FDreamSkillActionHandle& Handle)
{
#if DSK_WITH_STAGE
	if (Action != Handle || !IsPlaying() || bRestoring) { return false; }
	bRestoring = true;
	UE::DreamSkill::Presentation::AdvanceTo(*CastChecked<UDreamStageDirector>(Director()), Duration);
	return true;
#else
	return false;
#endif
}

bool FDreamSkillStagePlayer::Skip(const FDreamSkillActionHandle& Handle)
{
#if DSK_WITH_STAGE
	if (Action == Handle && IsPlaying())
	{
		return CastChecked<UDreamStageDirector>(Director())->StopPlay(PlayNumber);
	}
#endif
	return false;
}

void FDreamSkillStagePlayer::AdvanceTail(float Seconds)
{
#if DSK_WITH_STAGE
	if (!IsRestoring() || !FMath::IsFinite(Seconds) || Seconds <= 0.f) { return; }
	auto* Player = CastChecked<UDreamStageDirector>(Director());
	TailSeconds += Seconds;
	const double Target = FMath::Min(double(Player->GetEndSeconds()), Duration + TailSeconds);
	UE::DreamSkill::Presentation::AdvanceTo(*Player, float(Target));
#endif
}

void FDreamSkillStagePlayer::Reset()
{
#if DSK_WITH_STAGE
	if (bStarting) { bResetPending = true; return; }
	TGuardValue<bool> Guard(bStarting, true);
	if (auto* Player = Cast<UDreamStageDirector>(Director()))
	{
		Player->StopPlay(PlayNumber);
		Player->OnPlayEnded.Remove(Ended);
		if (IsValid(Player) && !Player->IsPlaying()) { Player->DestroyComponent(); }
	}
	Component.Reset();
	PlayNumber = 0;
	bRestoring = false;
	bResetPending = false;
	Action = {};
#endif
}
