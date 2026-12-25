// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillFeedback.h"

#include "Camera/CameraShakeBase.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Player.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Internationalization/TextChar.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

namespace UE::DreamSkill::Feedback
{
	// Cooked handlers keep the original call text. Accept only bare bindings, never object paths.
	static bool Binding(FStringView Text, FName& Out)
	{
		if (Text.IsEmpty() || Text.Len() >= NAME_SIZE) { return false; }
		for (int32 I = 0; I < Text.Len();)
		{
			int32 Width = 1;
			const UTF32CHAR Ch = FTextChar::GetCodepoint(Text.GetData() + I, &Width);
			if (Ch != TEXT('_') && !(Ch >= 0x3400 && Ch <= 0x4DBF) && !(Ch >= 0x4E00 && Ch <= 0x9FFF)
				&& !FTextChar::IsAlpha(Ch) && !(I && FTextChar::IsDigit(Ch))) { return false; }
			I += Width;
		}
		Out = FName(Text);
		return !Out.IsNone();
	}

	static bool Duration(FStringView Text, int32& Out)
	{
		if (!Text.EndsWith(TEXT("s"), ESearchCase::CaseSensitive)) { return false; }
		const bool bMs = Text.EndsWith(TEXT("ms"), ESearchCase::CaseSensitive);
		const FStringView Number = Text.LeftChop(bMs ? 2 : 1);
		if (Number.IsEmpty()) { return false; }
		bool bDecimal = false;
		for (int32 I = 0; I < Number.Len(); ++I)
		{
			if (Number[I] >= TEXT('0') && Number[I] <= TEXT('9')) { continue; }
			if (Number[I] != TEXT('.') || bDecimal || I == 0 || I + 1 == Number.Len()) { return false; }
			bDecimal = true;
		}
		const double Ms = FCString::Atod(*FString(Number)) * (bMs ? 1.0 : 1000.0);
		if (!FMath::IsFinite(Ms) || Ms <= 0 || Ms > MAX_int32) { return false; }
		Out = int32(FMath::RoundToInt64(Ms));
		return Out > 0;
	}

	static bool Location(FStringView Text, const TOptional<FVector>& HitPoint,
		const TMap<FName, AActor*>& Roles, FDreamSkillFeedback& Cue)
	{
		int32 Dot;
		if (Text.FindChar(TEXT('.'), Dot))
		{
			return HitPoint.IsSet() && Text.Left(Dot).TrimEnd().Equals(TEXT("Hit"))
				&& Text.RightChop(Dot + 1).TrimStart().Equals(TEXT("Point"));
		}
		FName Role;
		if (!Binding(Text, Role)) { return false; }
		AActor* Actor = Roles.FindRef(Role);
		if (!IsValid(Actor)) { return false; }
		Cue.Actor = Actor;
		Cue.Point = Actor->GetActorLocation();
		return true;
	}
}

bool FDreamSkillFeedbackSink::Parse(const FString& Call, const FDreamSkillActionHandle& Handle, FGuid EventId,
	const TOptional<FVector>& HitPoint, const TMap<FName, AActor*>& Roles, FDreamSkillFeedback& Out)
{
	using namespace UE::DreamSkill::Feedback;
	if (!EventId.IsValid() || !Handle.Owner.IsValid() || !Handle.ExecutionId.IsValid()
		|| Handle.ActionId.IsNone() || !Handle.Generation || Handle.Version <= 0) { return false; }
	const FStringView Text = FStringView(Call).TrimStartAndEnd();
	int32 Open;
	if (!Text.FindChar(TEXT('('), Open) || Text[Text.Len() - 1] != TEXT(')')) { return false; }
	const FStringView Verb = Text.Left(Open).TrimEnd();
	const FStringView Args = Text.LeftChop(1).RightChop(Open + 1).TrimStartAndEnd();
	FDreamSkillFeedback Cue;
	Cue.Handle = Handle;
	Cue.EventId = EventId;
	if (HitPoint.IsSet()) { Cue.Point = HitPoint.GetValue(); }

	if (Verb.Equals(TEXT("Shake")))
	{
		Cue.Kind = EDreamSkillCue::Shake;
		if (!Binding(Args, Cue.Asset)) { return false; }
	}
	else if (Verb.Equals(TEXT("HitStop")))
	{
		Cue.Kind = EDreamSkillCue::HitStop;
		if (!Duration(Args, Cue.DurationMs)) { return false; }
	}
	else if (Verb.Equals(TEXT("Sound")) || Verb.Equals(TEXT("SpawnFX")))
	{
		Cue.Kind = Verb.Equals(TEXT("Sound")) ? EDreamSkillCue::Sound : EDreamSkillCue::SpawnFX;
		int32 Comma;
		if (!Args.FindChar(TEXT(','), Comma) || !Binding(Args.Left(Comma).TrimEnd(), Cue.Asset)
			|| !Location(Args.RightChop(Comma + 1).TrimStart(), HitPoint, Roles, Cue)) { return false; }
	}
	else { return false; }
	if (Cue.Point.ContainsNaN()) { return false; }
	Out = Cue;
	return true;
}

bool FDreamSkillFeedbackSink::Play(AActor* Owner, const FDreamSkillFeedback& Cue, UObject* Asset)
{
	if (!IsValid(Owner) || !IsValid(Asset) || Cue.Point.ContainsNaN()
		|| !FMath::IsFinite(Cue.Amount) || Cue.Amount <= 0.f) { return false; }
	UWorld* World = Owner->GetWorld();
	if (!IsValid(World) || !World->IsGameWorld() || World->GetNetMode() == NM_DedicatedServer) { return false; }

	switch (Cue.Kind)
	{
	case EDreamSkillCue::SpawnFX:
		if (auto* System = Cast<UNiagaraSystem>(Asset))
		{
			return UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, System, Cue.Point, FRotator::ZeroRotator,
				FVector::OneVector, true, true, ENCPoolMethod::AutoRelease) != nullptr;
		}
		return false;
	case EDreamSkillCue::Sound:
		if (auto* Sound = Cast<USoundBase>(Asset); Sound && Sound->IsOneShot())
		{
			return UGameplayStatics::SpawnSoundAtLocation(World, Sound, Cue.Point, FRotator::ZeroRotator, Cue.Amount) != nullptr;
		}
		return false;
	case EDreamSkillCue::Shake:
	{
		auto* Class = Cast<UClass>(Asset);
		if (!Class || !Class->IsChildOf(UCameraShakeBase::StaticClass()) || Class->HasAnyClassFlags(CLASS_Abstract)
			|| Class->GetDefaultObject<UCameraShakeBase>()->GetCameraShakeDuration().IsInfinite()) { return false; }
		UPlayer* Player = Owner->GetNetOwningPlayerAnyRole();
		APlayerController* PC = IsValid(Player) ? Player->GetPlayerController(World) : nullptr;
		return IsValid(PC) && PC->IsLocalController() && IsValid(PC->PlayerCameraManager)
			&& PC->PlayerCameraManager->StartCameraShake(Class, Cue.Amount) != nullptr;
	}
	default:
		return false;
	}
}
