// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillResponse.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCourtDefense, "DreamSkill.Combat.Response.Defense",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FCourtDefense::RunTest(const FString&)
	{
		FReactionState Body;
		FContactSpec Hit{20, 40, 700, 200};
		auto Strike = [&](){ return Body.Receive(Hit,FVector::ForwardVector,false); };
		Body.bPerfect = Body.bDodging = Body.bParrying = true;
		TestTrue(TEXT("Perfect precedes parry"), Strike().Result==EContactResult::Perfect && Body.Counter>0);
		Body.Advance(.9f,true);
		TestEqual(TEXT("Counter expires"), Body.Counter,0.f);
		Body.bDodging = false;
		TestTrue(TEXT("Parry"), Strike().Result==EContactResult::Parried && Body.Health==100);
		Body.bGuarding = true;
		Hit.bParryable = false;
		TestTrue(TEXT("Unparryable still chips a guard"), Strike().Result==EContactResult::Guarded && FMath::IsNearlyEqual(Body.Health,95.6f));
		Body.bInvulnerable = true;
		TestFalse(TEXT("Invulnerability"), Strike().Confirmed());
		Body.bInvulnerable = false;
		Hit.Damage = -10;
		TestFalse(TEXT("Reject negative damage"), Strike().Confirmed());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCourtBreak, "DreamSkill.Combat.Response.BreakAndJuggle",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FCourtBreak::RunTest(const FString&)
	{
		FReactionState Body;
		Body.MaxPoise = Body.Poise = 50;
		FContactSpec Hit{8, 25, 700, 200};
		auto Strike = [&](bool Airborne){ return Body.Receive(Hit,FVector::ForwardVector,Airborne); };
		const auto Armor = Strike(false);
		TestTrue(TEXT("Armor resists launch"), Armor.Impulse.IsNearlyZero() && Body.Stun==0);
		const float Half = Body.Freeze*.5f;
		TestEqual(TEXT("Hit stop"), Body.Advance(Half,true),0.f);
		TestTrue(TEXT("Long frame only consumes remaining stop"), FMath::IsNearlyEqual(Body.Advance(Half+.1f,true),.1f));
		const auto Break = Strike(false);
		TestTrue(TEXT("Break permits launch"), Break.Result==EContactResult::Break && Break.Impulse.Z>0);
		TestTrue(TEXT("First air hit"), Strike(true).Impulse.Z>0);
		TestTrue(TEXT("Second air hit"), Strike(true).Impulse.Z>0);
		TestTrue(TEXT("Force landing"), Strike(true).Impulse.Z<0);
		Body.Advance(4,true);
		TestTrue(TEXT("Landing and poise recovery"), Body.AirHits==0 && Body.Poise==50);
		Hit.Damage=1000;
		TestTrue(TEXT("Death"), Strike(false).Result==EContactResult::Dead && Body.Health==0);
		TestFalse(TEXT("No repeat death"), Strike(false).Confirmed());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCourtInput, "DreamSkill.Combat.Response.InputPriority",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FCourtInput::RunTest(const FString&)
	{
		FCombatBuffer B;
		B.Offer("Light",1,0,.18);
		B.Offer("Guard",3,.03,.18);
		B.Offer("Light",1,.04,.18);
		TestEqual(TEXT("Defense takes priority"),B.Peek(.2),FName("Guard"));
		TestTrue(TEXT("Expired"),B.Peek(.211).IsNone());
		B.Offer("Light",1,.25,.18);
		TestEqual(TEXT("Expired input no longer blocks"),B.Peek(.25),FName("Light"));
		B.Clear();
		TestTrue(TEXT("No queued move after reset"),B.Peek(.25).IsNone());
		return true;
	}
}
#endif
