// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillFeedback.h"

#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Feedback
{
	using FSink = FDreamSkillFeedbackSink;
	using EKind = EDreamSkillCue;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskFeedbackHit, "DreamSkill.Presentation.Feedback.ConfirmedHit",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskFeedbackHit::RunTest(const FString& Parameters)
	{
		FDreamSkillActionHandle Handle{FGuid::NewGuid(), FGuid::NewGuid(), TEXT("Slash"), 2, 4};
		const FVector Impact(25, 130, 77);
		const FGuid Ice = FGuid::NewGuid(), Sound = FGuid::NewGuid();
		FDreamSkillFeedback Cue;
		TestTrue(TEXT("FrostSlash burst retains the contact and full action identity"),
			FSink::Parse(TEXT("SpawnFX(NS_IceImpact, Hit.Point)"), Handle, Ice, Impact, {}, Cue)
			&& Cue.Kind == EKind::SpawnFX && Cue.Asset == TEXT("NS_IceImpact") && Cue.Handle == Handle
			&& Cue.EventId == Ice && Cue.Point == Impact && !Cue.Actor.IsValid());
		TestTrue(TEXT("Same impact, distinct sound key, whitespace around the member selector"),
			FSink::Parse(TEXT(" Sound( S_IceHit , Hit . Point ) "), Handle, Sound, Impact, {}, Cue)
			&& Cue.Kind == EKind::Sound && Cue.Asset == TEXT("S_IceHit") && Cue.EventId == Sound && Cue.Point == Impact);
		TestTrue(TEXT("World origin is a valid contact"),
			FSink::Parse(TEXT("Sound(S_IceHit, Hit.Point)"), Handle, FGuid::NewGuid(), FVector::ZeroVector, {}, Cue)
			&& Cue.Point.IsZero());
		TestTrue(TEXT("Hit stop is a request in milliseconds with no asset"),
			FSink::Parse(TEXT("HitStop(60ms)"), Handle, FGuid::NewGuid(), Impact, {}, Cue)
			&& Cue.Kind == EKind::HitStop && Cue.DurationMs == 60 && Cue.Asset.IsNone() && Cue.Point == Impact);
		TestTrue(TEXT("Seconds also resolve to milliseconds"),
			FSink::Parse(TEXT("HitStop(0.06s)"), Handle, FGuid::NewGuid(), Impact, {}, Cue) && Cue.DurationMs == 60);

		Handle.ActionId = TEXT("Cast");
		++Handle.Generation;
		TestTrue(TEXT("FrozenWorld shake carries the new generation and no previous duration"),
			FSink::Parse(TEXT("Shake(CS_Heavy)"), Handle, FGuid::NewGuid(), Impact, {}, Cue)
			&& Cue.Kind == EKind::Shake && Cue.Asset == TEXT("CS_Heavy") && Cue.Handle == Handle
			&& Cue.DurationMs == 0 && Cue.Amount == 1.f);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskFeedbackRoles, "DreamSkill.Presentation.Feedback.RoleAndGrant",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskFeedbackRoles::RunTest(const FString& Parameters)
	{
		FTestWorldWrapper World;
		if (!TestTrue(TEXT("Create world"), World.CreateTestWorld(EWorldType::Game))) { return false; }
		AActor* Hero = World.GetTestWorld()->SpawnActor<AActor>();
		if (!TestNotNull(TEXT("Create role"), Hero)) { return false; }
		USceneComponent* Root = NewObject<USceneComponent>(Hero);
		Hero->SetRootComponent(Root);
		Root->RegisterComponent();
		const FVector Position(190, 80, 50);
		Root->SetWorldLocation(Position);
		TMap<FName, AActor*> Roles;
		Roles.Add(TEXT("Hero"), Hero);
		const FDreamSkillActionHandle Handle{FGuid::NewGuid(), FGuid::NewGuid(), TEXT("Step"), 1, 1};
		FDreamSkillFeedback Cue;
		const auto Grant = [&](const FString& Call) { return FSink::Parse(Call, Handle, FGuid::NewGuid(), {}, Roles, Cue); };
		TestFalse(TEXT("Grant has no contact"), Grant(TEXT("Sound(S_Perfect, Hit.Point)")));
		TestTrue(TEXT("PerfectDodge grant resolves Hero"), Grant(TEXT("Sound(S_Perfect, Hero)"))
			&& Cue.Actor.Get() == Hero && Cue.Point == Position);
		Root->SetWorldLocation(FVector::ZeroVector);
		TestTrue(TEXT("Location is captured at dispatch"), Cue.Point == Position);
		TestFalse(TEXT("No asset fallback"), FSink::Play(Hero, Cue, nullptr));
		TestFalse(TEXT("Reject wrong asset type"), FSink::Play(Hero, Cue, Hero));
		TestTrue(TEXT("Explicit role wins over an available contact"),
			FSink::Parse(TEXT("SpawnFX(NS_IceImpact, Hero)"), Handle, FGuid::NewGuid(), Position, Roles, Cue)
			&& Cue.Actor.Get() == Hero && Cue.Point.IsZero());
		TestTrue(TEXT("Native playback leaves hit stop to the project"),
			Grant(TEXT("HitStop(60ms)")) && !FSink::Play(Hero, Cue, Hero));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskFeedbackReject, "DreamSkill.Presentation.Feedback.Rejections",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskFeedbackReject::RunTest(const FString& Parameters)
	{
		const FDreamSkillActionHandle Handle{FGuid::NewGuid(), FGuid::NewGuid(), TEXT("Cast"), 1, 1};
		const FGuid Id = FGuid::NewGuid();
		FDreamSkillFeedback Cue;
		TestFalse(TEXT("Missing action"), FSink::Parse(TEXT("Shake(CS_Heavy)"), {}, Id, {}, {}, Cue));
		TestFalse(TEXT("Missing event key"), FSink::Parse(TEXT("Shake(CS_Heavy)"), Handle, {}, {}, {}, Cue));
		for (const TCHAR* Call : {
			TEXT("Emit(Combat.PerfectDodge)"), TEXT("ApplyEffect(GE_IceDamage, Self)"),
			TEXT("Shake(/Game/Effects/CS_Heavy)"), TEXT("Shake(None)"), TEXT("Shake(CS_Heavy, 2)"),
			TEXT("Sound(S_IceHit, Missing)"), TEXT("Sound(S_IceHit, Hit.Target)"), TEXT("SpawnFX(NS_IceImpact)"),
			TEXT("HitStop(0ms)"), TEXT("HitStop(-1ms)"), TEXT("HitStop(60)"), TEXT("HitStop(1.2.3s)"),
			TEXT("HitStop(2147483648ms)"), TEXT("Shake(CS_Heavy) Emit(Combat.Test)") })
		{
			TestFalse(Call, FSink::Parse(Call, Handle, Id, FVector::ZeroVector, {}, Cue));
		}
		const FString TooLong = TEXT("Shake(") + FString::ChrN(NAME_SIZE, TEXT('X')) + TEXT(")");
		TestFalse(TEXT("Bound names must fit FName"), FSink::Parse(TooLong, Handle, Id, {}, {}, Cue));
		return !HasAnyErrors();
	}
}
#endif
